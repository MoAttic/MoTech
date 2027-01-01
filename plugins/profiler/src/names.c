#include "internal.h"

#include <inttypes.h>
#include <link.h>
#include <stdlib.h>
#include <string.h>

/*
 * The names of the functions. They come from the symbol table of the file that holds the code, so a
 * static function has its name too, which dladdr never gives. The names of C++ are made readable
 * when the program holds the C++ library. A file without symbols gives the offset in place of a
 * name.
 */

/** The bytes of a name made from a file and an offset. */
enum { OFFSET_NAME = 512 };
/** The bases of the numbers in the map of the process. */
constexpr int HEX_BASE = 16;
/** The bits of a symbol that hold its kind. */
constexpr unsigned KIND_BITS = 0xf;

/** One function or variable of a file. */
typedef struct Symbol {
    uintptr_t at; /* in the file */
    size_t bytes;
    const char *name; /* in the texts of the module */
    char *readable;   /* of C++, made when it is asked for first */
} Symbol;

/** The symbols of one kind, by their address. */
typedef struct Symbols {
    Symbol *rows;
    size_t count;
} Symbols;

/** One loaded file with code: the program or a library. */
typedef struct Module {
    struct Module *next;
    uintptr_t low, high; /* the addresses it covers */
    uintptr_t bias;      /* what the loader added to each address of the file */
    uintptr_t head;      /* the address of its first byte */
    uint64_t start;      /* where it begins inside the file, as a library in a package does */
    char *path;
    char *texts;
    Symbols functions, objects;
} Module;

/** One section of a file with its table of texts. */
typedef struct Table {
    ElfW(Shdr) symbols, texts;
} Table;

static Module *g_modules;
static char g_offset_name[OFFSET_NAME];

/* The C++ library has it. A program without one leaves it null. */
#pragma weak __cxa_demangle
char *__cxa_demangle(const char *name, char *out, size_t *length, int *status);

/** The address of an instruction. The lowest bit of a 32 bit ARM one only names its mode. */
static uintptr_t code_address(uintptr_t address) {
#if defined(__arm__)
    return address & ~(uintptr_t)1;
#else
    return address;
#endif
}

/** Reads bytes of a module, counted from its own beginning. */
static bool read_part(FILE *file, const Module *module, uint64_t at, void *out, size_t bytes) {
    return fseeko(file, (off_t)(module->start + at), SEEK_SET) == 0 &&
           fread(out, 1, bytes, file) == bytes;
}

/** Reads a new block of a module, with a zero byte after it. Null when it cannot be had. */
static char *read_block(FILE *file, const Module *module, const ElfW(Shdr) * section) {
    char *block = (char *)calloc((size_t)section->sh_size + 1, 1);
    if (block && !read_part(file, module, section->sh_offset, block, (size_t)section->sh_size)) {
        free(block);
        block = nullptr;
    }
    return block;
}

/** Finds the symbols of a file: all of them, or the exported ones of a stripped file. */
static bool find_table(FILE *file, const Module *module, Table *out) {
    ElfW(Ehdr) head;
    if (!read_part(file, module, 0, &head, sizeof head) ||
        memcmp(head.e_ident, ELFMAG, SELFMAG) != 0) {
        return false;
    }
    uint32_t found = SHT_NULL;
    for (uint32_t i = 0; i < head.e_shnum && found != SHT_SYMTAB; i++) {
        ElfW(Shdr) section;
        const uint64_t at = (uint64_t)head.e_shoff + (uint64_t)i * sizeof section;
        if (!read_part(file, module, at, &section, sizeof section)) {
            return false;
        }
        if (section.sh_type == SHT_SYMTAB || section.sh_type == SHT_DYNSYM) {
            found = section.sh_type;
            out->symbols = section;
        }
    }
    const uint64_t texts = (uint64_t)head.e_shoff + out->symbols.sh_link * sizeof(ElfW(Shdr));
    return found != SHT_NULL && read_part(file, module, texts, &out->texts, sizeof out->texts);
}

/** Orders symbols by their address. */
static int by_address(const void *left, const void *right) {
    const Symbol *a = (const Symbol *)left;
    const Symbol *b = (const Symbol *)right;
    return (a->at > b->at) - (a->at < b->at);
}

/** Keeps the symbols of one kind, a function or a variable, of a symbol table. */
static Symbols keep_kind(const Module *module, const ElfW(Sym) * rows, const Table *table,
                         unsigned kind) {
    const size_t count = (size_t)table->symbols.sh_size / sizeof *rows;
    Symbol *room = (Symbol *)calloc(count + 1, sizeof(Symbol));
    if (!room) {
        return (Symbols){0};
    }
    Symbols kept = {.rows = room};
    for (size_t i = 0; i < count; i++) {
        const bool wanted = (rows[i].st_info & KIND_BITS) == kind;
        const bool named = rows[i].st_name != 0 && rows[i].st_name < table->texts.sh_size;
        if (wanted && named && rows[i].st_value != 0) {
            const uintptr_t at = (uintptr_t)rows[i].st_value;
            kept.rows[kept.count++] = (Symbol){.at = kind == STT_FUNC ? code_address(at) : at,
                                               .bytes = (size_t)rows[i].st_size,
                                               .name = module->texts + rows[i].st_name};
        }
    }
    if (kept.count > 0) {
        qsort(kept.rows, kept.count, sizeof(Symbol), by_address);
    }
    return kept;
}

/** Reads the symbols of a module. One whose file cannot be read stays without names. */
static void read_symbols(Module *module) {
    FILE *file = fopen(module->path, "rb");
    if (!file) {
        return;
    }
    Table table = {0};
    if (find_table(file, module, &table)) {
        module->texts = read_block(file, module, &table.texts);
        char *rows = read_block(file, module, &table.symbols);
        if (module->texts && rows) {
            const ElfW(Sym) *symbols = (const ElfW(Sym) *)(const void *)rows;
            module->functions = keep_kind(module, symbols, &table, STT_FUNC);
            module->objects = keep_kind(module, symbols, &table, STT_OBJECT);
        }
        free(rows);
    }
    if (fclose(file) != 0) {
        mp_fail(MOTECH_ERR_IO);
    }
}

/** Takes the path and the place of a module from a line of the map, when the line holds it. */
static bool take_line(Module *module, char *line) {
    char *at = line;
    const uintptr_t low = (uintptr_t)strtoull(at, &at, HEX_BASE);
    const uintptr_t high = *at == '-' ? (uintptr_t)strtoull(at + 1, &at, HEX_BASE) : 0;
    char *path = strchr(at, '/');
    if (module->head < low || module->head >= high || !path) {
        return false;
    }
    char *offset = strchr(at + (*at == ' '), ' '); /* past the rights */
    if (!offset) {
        return false;
    }
    module->start = strtoull(offset, nullptr, HEX_BASE) + (module->head - low);
    path[strcspn(path, "\n")] = 0;
    char *copy = strdup(path);
    if (!copy) {
        return false;
    }
    module->path = copy;
    return true;
}

/**
 * Finds the file of a module. The map names the package when Android runs a library straight out of
 * one, and where in the package it begins.
 */
static void find_file(Module *module) {
    FILE *map = fopen("/proc/self/maps", "r");
    if (!map) {
        return;
    }
    char *line = nullptr;
    size_t room = 0;
    bool found = false;
    while (!found && getline(&line, &room, map) >= 0) {
        found = take_line(module, line);
    }
    free(line);
    if (fclose(map) != 0) {
        mp_fail(MOTECH_ERR_IO);
    }
}

/** Fills a module from a loaded file when the file covers the address in it. */
static int match_module(struct dl_phdr_info *info, [[maybe_unused]] size_t size, void *wanted) {
    Module *module = (Module *)wanted;
    const uintptr_t address = module->low;
    uintptr_t low = UINTPTR_MAX;
    uintptr_t high = 0;
    uintptr_t head = 0;
    for (size_t i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *part = &info->dlpi_phdr[i];
        const uintptr_t from = (uintptr_t)(info->dlpi_addr + part->p_vaddr);
        if (part->p_type == PT_LOAD && from < low) {
            low = from;
            head = from - (uintptr_t)part->p_offset;
        }
        if (part->p_type == PT_LOAD && from + part->p_memsz > high) {
            high = from + (uintptr_t)part->p_memsz;
        }
    }
    if (address < low || address >= high) {
        return 0;
    }
    module->low = low;
    module->high = high;
    module->head = head;
    module->bias = (uintptr_t)info->dlpi_addr;
    return 1;
}

/** The module that covers an address, read when it is met first. Null without one. */
static Module *module_of(uintptr_t address) {
    for (Module *known = g_modules; known; known = known->next) {
        if (address >= known->low && address < known->high) {
            return known;
        }
    }
    Module found = {.low = address};
    Module *module =
        dl_iterate_phdr(match_module, &found) ? (Module *)malloc(sizeof found) : nullptr;
    if (!module) {
        return nullptr;
    }
    *module = found;
    module->next = g_modules;
    g_modules = module;
    find_file(module);
    if (module->path) {
        read_symbols(module);
    }
    return module;
}

/** The symbol that begins at an address of a module, or null. */
static Symbol *symbol_at(const Module *module, uintptr_t at) {
    const Symbol key = {.at = at};
    const Symbols *all = &module->functions;
    return all->count > 0 ? (Symbol *)bsearch(&key, all->rows, all->count, sizeof key, by_address)
                          : nullptr;
}

/** The variable of a module that holds an address, or null. */
static Symbol *object_around(const Module *module, uintptr_t at) {
    const Symbols *all = &module->objects;
    size_t low = 0;
    size_t high = all->count;
    while (low < high) { /* ends at the first variable past the address */
        const size_t middle = low + (high - low) / 2;
        if (all->rows[middle].at <= at) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    Symbol *last = low > 0 ? &all->rows[low - 1] : nullptr;
    return last && at - last->at < last->bytes ? last : nullptr;
}

/** The name of a symbol as its source spells it. */
static const char *readable(Symbol *symbol) {
    static const char MANGLED[] = "_Z";
    const bool mangled = strncmp(symbol->name, MANGLED, sizeof MANGLED - 1) == 0;
    if (!symbol->readable && mangled && __cxa_demangle) {
        int status = 0;
        symbol->readable = __cxa_demangle(symbol->name, nullptr, nullptr, &status);
    }
    return symbol->readable ? symbol->readable : symbol->name;
}

const char *mp_function_name(const void *function) {
    const uintptr_t address = code_address((uintptr_t)function);
    const Module *module = module_of(address);
    const uintptr_t at = address - (module ? module->bias : 0);
    Symbol *symbol = module ? symbol_at(module, at) : nullptr;
    if (symbol) {
        return readable(symbol);
    }
    const char *file = module && module->path ? mp_base_name(module->path) : "unknown";
    const int length = snprintf(g_offset_name, sizeof g_offset_name, "%s+0x%" PRIxPTR, file, at);
    return length > 0 ? g_offset_name : file;
}

const char *mp_object_name(const void *object) {
    const uintptr_t address = (uintptr_t)object;
    const Module *module = module_of(address);
    const uintptr_t at = address - (module ? module->bias : 0);
    Symbol *symbol = module ? object_around(module, at) : nullptr;
    if (symbol && symbol->at == at) {
        return readable(symbol);
    }
    const int length = symbol
                           ? snprintf(g_offset_name, sizeof g_offset_name, "%s+0x%" PRIxPTR,
                                      readable(symbol), at - symbol->at)
                           : snprintf(g_offset_name, sizeof g_offset_name, "0x%" PRIxPTR, address);
    return length > 0 ? g_offset_name : "unknown";
}

const char *mp_call_name(const void *what, bool zone) {
    return zone ? ((const MoTechProfileSite *)what)->name : mp_function_name(what);
}

/** Frees the symbols of one kind. */
static void free_symbols(const Symbols *symbols) {
    for (size_t i = 0; i < symbols->count; i++) {
        free(symbols->rows[i].readable);
    }
    free(symbols->rows);
}

/** Frees one module. */
static void free_module(Module *module) {
    free_symbols(&module->functions);
    free_symbols(&module->objects);
    free(module->texts);
    free(module->path);
    free(module);
}

void mp_names_free(void) {
    while (g_modules) {
        Module *next = g_modules->next;
        free_module(g_modules);
        g_modules = next;
    }
}
