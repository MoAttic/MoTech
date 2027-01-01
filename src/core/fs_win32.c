#include "motech/file_view.h"
#include "motech/fs.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sddl.h>

/**
 * @module The disk of Windows behind the file system seam. It MUST keep every rule of the table and
 * treat every reparse point as a symbolic link that is never followed.
 */

/* The longest path a caller gives, in bytes with its NUL byte. */
constexpr int PATH_CAP = 4096;
/* The longest absolute path in wide characters. The current folder may come before the path. */
constexpr DWORD FULL_CAP = 8192;
/* The longest prefix that widen puts before an absolute path. */
constexpr size_t PREFIX_CAP = 8;
constexpr size_t WIDE_CAP = FULL_CAP + PREFIX_CAP;
/* One name in UTF-8. The system gives at most 259 wide characters of up to 3 bytes each. */
constexpr int NAME_CAP = 1024;
/* The most bytes of one read or write call, whose size is a 32 bit number. */
constexpr DWORD CHUNK_BYTES = 1U << 30;
constexpr unsigned SIZE_WORD_BITS = 32;
/* The length of a drive name such as "C:". */
constexpr size_t DRIVE_LEN = 2;

static const wchar_t TMP_SUFFIX[] = L".tmp";
/* Full access for the owner and the system, and nothing that the folder hands down. */
static const wchar_t PRIVATE_ACCESS[] = L"D:P(A;;FA;;;OW)(A;;FA;;;SY)";
static const wchar_t DEVICE_PREFIX[] = L"\\\\.\\";
static const wchar_t SHARE_PREFIX[] = L"\\\\";
/* These two lift the path limit of 260 characters and keep the names exactly as written. */
static const wchar_t LONG_PREFIX[] = L"\\\\?\\";
static const wchar_t LONG_SHARE_PREFIX[] = L"\\\\?\\UNC\\";

/** An absolute path as the system takes it, with its length in characters. */
typedef struct WidePath {
    size_t len;
    wchar_t text[WIDE_CAP];
} WidePath;

/** Names why a path was not reached: nothing there, or a failure. */
static int open_status(DWORD error) {
    /* ERROR_DIRECTORY says that a part of the path is a file and no folder */
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ||
                   error == ERROR_DIRECTORY
               ? MOTECH_ERR_NOT_FOUND
               : MOTECH_ERR_IO;
}

/** Names how a write ended: well, with no room on the disk or with another failure. */
static int write_status(DWORD error) {
    if (error == ERROR_SUCCESS) {
        return MOTECH_OK;
    }
    bool full = error == ERROR_DISK_FULL || error == ERROR_HANDLE_DISK_FULL;
    return full ? MOTECH_ERR_FULL : MOTECH_ERR_IO;
}

/** Tells whether a byte of a path separates two components. */
static bool is_separator(char c) {
    return c == '/' || c == '\\';
}

/** Finds where the component that ends at `len` begins. A drive such as "C:" is no part of it. */
static size_t part_start(const char *path, size_t len) {
    size_t start = len;
    while (start > 0 && !is_separator(path[start - 1])) {
        bool drive_end = start == DRIVE_LEN && path[start - 1] == ':';
        if (drive_end) {
            break;
        }
        start--;
    }
    return start;
}

/** Tells whether a component is empty or only dots and spaces, which Windows drops or resolves. */
static bool nameless(const char *part, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (part[i] != '.' && part[i] != ' ') {
            return false;
        }
    }
    return true;
}

/** Tells whether a path ends in a name. Without one the system would write some other file. */
static bool has_name(const char *path) {
    size_t len = strlen(path);
    size_t start = part_start(path, len);
    return !nameless(path + start, len - start);
}

/**
 * Tells whether a path names no entry of its own: a drive alone, or a last component of only dots
 * and spaces, past the separators and "." components after it. The system resolves those by the
 * text alone, so they would name the current folder or one above.
 */
static bool names_no_entry(const char *path) {
    size_t len = strlen(path);
    if (len == DRIVE_LEN && path[1] == ':') {
        return true;
    }
    while (len > 0) {
        bool trailing = is_separator(path[len - 1]);
        if (!trailing) {
            trailing = path[len - 1] == '.' && len > 1 && is_separator(path[len - 2]);
        }
        if (!trailing) {
            break;
        }
        len--;
    }
    size_t start = part_start(path, len);
    return len > start && nameless(path + start, len - start);
}

/**
 * Tells whether Windows would drop dots or spaces from the end of some component and so reach
 * another name. The components "." and ".." are no names.
 */
static bool aliased(const char *path) {
    for (size_t end = strlen(path); end > 0;) {
        size_t start = part_start(path, end);
        const char *part = path + start;
        size_t n = end - start;
        bool dropped = n > 0;
        if (dropped) {
            dropped = part[n - 1] == '.' || part[n - 1] == ' ';
        }
        if (dropped) {
            bool dot_name = n <= 2 && part[0] == '.' && part[n - 1] == '.';
            if (!dot_name) {
                return true;
            }
        }
        end = start > 0 ? start - 1 : 0; /* past the separator or the colon of a drive */
    }
    return false;
}

/** Tells whether a text begins with the given prefix. */
static bool starts_with(const wchar_t *text, const wchar_t *prefix) {
    return wcsncmp(text, prefix, wcslen(prefix)) == 0;
}

/** Cuts a path back to a length it had before. */
static void cut(WidePath *path, size_t len) {
    path->len = len;
    path->text[len] = 0;
}

/** Adds text to the end of a path, or changes nothing when it does not fit. */
static bool append(WidePath *path, const wchar_t *text) {
    size_t n = wcslen(text);
    if (path->len + n >= WIDE_CAP) {
        return false;
    }
    (void)wmemcpy(path->text + path->len, text, n + 1);
    path->len += n;
    return true;
}

/** Goes from a folder to a name inside it. */
static bool enter(WidePath *path, const wchar_t *name) {
    size_t len = path->len;
    bool slashed = len > 0 && path->text[len - 1] == L'\\';
    bool separated = slashed || append(path, L"\\");
    if (separated && append(path, name)) {
        return true;
    }
    cut(path, len);
    return false;
}

/** Goes from a name back to its folder, never above the first `root` characters. */
static void leave(WidePath *path, size_t root) {
    size_t len = path->len;
    while (len > root && path->text[len - 1] != L'\\') {
        len--;
    }
    cut(path, len > root ? len - 1 : root);
}

/** Tells whether a full path names a stream inside a file, by a colon past its drive. */
static bool names_stream(const wchar_t *rest) {
    const wchar_t *names = rest[0] != 0 && rest[1] == L':' ? rest + DRIVE_LEN : rest;
    return wcschr(names, L':') != nullptr;
}

/** Resolves a UTF-8 path to the full wide path that the system gives it, or returns the reason. */
static DWORD resolve(const char *path, wchar_t full[FULL_CAP]) {
    if (path[0] == 0) {
        return ERROR_PATH_NOT_FOUND;
    }
    if (aliased(path)) {
        return ERROR_INVALID_NAME; /* the system would reach another name */
    }
    wchar_t given[PATH_CAP];
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, given, PATH_CAP) == 0) {
        return ERROR_INVALID_NAME;
    }
    DWORD size = GetFullPathNameW(given, FULL_CAP, full, nullptr);
    if (size == 0 || size >= FULL_CAP || starts_with(full, DEVICE_PREFIX)) {
        return ERROR_INVALID_NAME;
    }
    return ERROR_SUCCESS;
}

/**
 * Turns a UTF-8 path into an absolute wide path without a length limit.
 * Returns ERROR_SUCCESS or the reason. A device name such as "con", a stream name such as
 * "file:stream" and a name that ends in a dot or a space are refused.
 */
static DWORD widen(const char *path, WidePath *out) {
    wchar_t full[FULL_CAP];
    DWORD reason = resolve(path, full);
    if (reason != ERROR_SUCCESS) {
        return reason;
    }
    const wchar_t *prefix = LONG_PREFIX;
    const wchar_t *rest = full;
    if (starts_with(full, LONG_PREFIX)) {
        rest += wcslen(LONG_PREFIX);
    } else if (starts_with(full, SHARE_PREFIX)) {
        prefix = LONG_SHARE_PREFIX;
        rest += wcslen(SHARE_PREFIX);
    }
    if (names_stream(rest)) {
        return ERROR_INVALID_NAME;
    }
    cut(out, 0);
    if (!append(out, prefix) || !append(out, rest)) {
        return ERROR_INVALID_NAME;
    }
    /* a slash at the end belongs only to the root of a drive */
    if (out->len > 2 && out->text[out->len - 1] == L'\\' && out->text[out->len - 2] != L':') {
        cut(out, out->len - 1);
    }
    return ERROR_SUCCESS;
}

/** Names what lies at a wide path without following a link. */
static MoTechFsKind kind_of(const WidePath *path) {
    DWORD attributes = GetFileAttributesW(path->text);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DEVICE) != 0) {
        return MOTECH_FS_MISSING;
    }
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return MOTECH_FS_SYMLINK;
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? MOTECH_FS_DIR : MOTECH_FS_FILE;
}

/** Names what lies at a path, where a path the system refuses holds nothing. */
static MoTechFsKind win32_kind([[maybe_unused]] void *self, const char *path) {
    WidePath wide;
    return widen(path, &wide) == ERROR_SUCCESS ? kind_of(&wide) : MOTECH_FS_MISSING;
}

/** Fills a buffer from an open file and tells how many bytes came before its end. */
static bool fill(HANDLE file, unsigned char *buf, size_t size, size_t *len) {
    *len = 0;
    while (*len < size) {
        size_t left = size - *len;
        DWORD want = left < CHUNK_BYTES ? (DWORD)left : CHUNK_BYTES;
        DWORD got = 0;
        if (ReadFile(file, buf + *len, want, &got, nullptr) == 0) {
            return false;
        }
        if (got == 0) {
            break; /* another process made the file shorter */
        }
        *len += got;
    }
    return true;
}

/**
 * Reads an open regular file into a new buffer with one NUL byte after the data. A path that does
 * not end in a name asks for a folder, so a file is not found there.
 */
static int read_file(HANDLE file, bool named, size_t max, void **data, size_t *size) {
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileInformationByHandle(file, &info) == 0) {
        return MOTECH_ERR_IO;
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return MOTECH_ERR_INVALID;
    }
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 || !named) {
        return MOTECH_ERR_NOT_FOUND;
    }
    uint64_t bytes = ((uint64_t)info.nFileSizeHigh << SIZE_WORD_BITS) | info.nFileSizeLow;
    if (bytes > max) {
        return MOTECH_ERR_FORMAT;
    }
    if (bytes >= SIZE_MAX) {
        return MOTECH_ERR_NOMEM;
    }
    unsigned char *buf = (unsigned char *)malloc((size_t)bytes + 1);
    if (buf == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    size_t len = 0;
    if (!fill(file, buf, (size_t)bytes, &len)) {
        free(buf);
        return MOTECH_ERR_IO;
    }
    buf[len] = 0;
    *data = buf;
    *size = len;
    return MOTECH_OK;
}

/** Reads a whole regular file and refuses a link. */
static int win32_read([[maybe_unused]] void *self, const char *path, size_t max, void **data,
                      size_t *size) {
    WidePath wide;
    DWORD error = widen(path, &wide);
    if (error != ERROR_SUCCESS) {
        return open_status(error);
    }
    /* the handle is that of the link itself, and the backup flag lets a folder open as well */
    HANDLE file = CreateFileW(
        wide.text, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return open_status(GetLastError());
    }
    int rc = read_file(file, has_name(path), max, data, size);
    (void)CloseHandle(file);
    return rc;
}

/** Removes one file, link or empty folder. The target of a link stays as it is. */
static bool remove_one(const WidePath *path, DWORD attributes) {
    if ((attributes & FILE_ATTRIBUTE_READONLY) != 0) {
        /* a failure here shows in the removal itself */
        (void)SetFileAttributesW(path->text, attributes & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    }
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? RemoveDirectoryW(path->text) != 0
                                                        : DeleteFileW(path->text) != 0;
}

/** Writes all bytes into a new file, which must not exist yet, and returns why it could not. */
static DWORD write_new(const WidePath *path, const unsigned char *bytes, size_t size,
                       SECURITY_ATTRIBUTES *access) {
    HANDLE file = CreateFileW(path->text, GENERIC_WRITE, 0, access, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError();
    }
    DWORD error = ERROR_SUCCESS;
    size_t done = 0;
    while (error == ERROR_SUCCESS && done < size) {
        size_t left = size - done;
        DWORD want = left < CHUNK_BYTES ? (DWORD)left : CHUNK_BYTES;
        DWORD put = 0;
        if (WriteFile(file, bytes + done, want, &put, nullptr) == 0) {
            error = GetLastError();
        } else if (put == 0) {
            error = ERROR_WRITE_FAULT;
        }
        done += put;
    }
    if (CloseHandle(file) == 0 && error == ERROR_SUCCESS) {
        error = GetLastError();
    }
    return error;
}

/** Clears the place of a temporary file. A stale one never carries over, and a folder stays. */
static bool clear_stale(const WidePath *tmp) {
    DWORD stale = GetFileAttributesW(tmp->text);
    if (stale == INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    return (stale & FILE_ATTRIBUTE_DIRECTORY) == 0 && remove_one(tmp, stale);
}

/** Moves a file in one step and replaces the one at the target. */
static bool move_over(const WidePath *from, const WidePath *to) {
    return MoveFileExW(from->text, to->text, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) !=
           0;
}

/** The content of a file. */
typedef struct Bytes {
    const unsigned char *data;
    size_t size;
} Bytes;

/** Writes the temporary file and moves it over the other one. A failure leaves only the old one. */
static int store_file(const WidePath *path, const WidePath *tmp, Bytes bytes,
                      SECURITY_ATTRIBUTES *access) {
    DWORD error = write_new(tmp, bytes.data, bytes.size, access);
    if (error == ERROR_SUCCESS && !move_over(tmp, path)) {
        error = GetLastError();
    }
    if (error != ERROR_SUCCESS) {
        (void)DeleteFileW(tmp->text);
    }
    return write_status(error);
}

/** Replaces a file through a temporary file beside it and one move. */
static int replace_file(const char *path, const void *data, size_t size,
                        SECURITY_ATTRIBUTES *access) {
    WidePath wide;
    const Bytes bytes = {(const unsigned char *)data, size};
    bool missing_data = data == nullptr && size > 0;
    if (!has_name(path) || aliased(path) || missing_data) {
        return MOTECH_ERR_INVALID;
    }
    if (widen(path, &wide) != ERROR_SUCCESS) {
        return MOTECH_ERR_IO;
    }
    WidePath tmp = wide;
    if (!append(&tmp, TMP_SUFFIX)) {
        return MOTECH_ERR_INVALID;
    }
    if (kind_of(&wide) == MOTECH_FS_SYMLINK || kind_of(&tmp) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    return clear_stale(&tmp) ? store_file(&wide, &tmp, bytes, access) : MOTECH_ERR_IO;
}

/** Moves a file over another one of the same volume. */
static int win32_move([[maybe_unused]] void *self, const char *from, const char *to) {
    WidePath source;
    WidePath target;
    if (widen(from, &source) != ERROR_SUCCESS) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!has_name(to) || widen(to, &target) != ERROR_SUCCESS) {
        return MOTECH_ERR_INVALID;
    }
    MoTechFsKind kind = kind_of(&source);
    if (kind == MOTECH_FS_SYMLINK || kind_of(&target) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID;
    }
    if (kind != MOTECH_FS_FILE) {
        return MOTECH_ERR_NOT_FOUND;
    }
    return move_over(&source, &target) ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Replaces a file that takes its access from its folder. */
static int win32_write([[maybe_unused]] void *self, const char *path, const void *data,
                       size_t size) {
    return replace_file(path, data, size, nullptr);
}

/** Replaces a file that its owner and the system alone can read. */
static int win32_write_private([[maybe_unused]] void *self, const char *path, const void *data,
                               size_t size) {
    SECURITY_ATTRIBUTES access = {.nLength = sizeof(access)};
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            PRIVATE_ACCESS, SDDL_REVISION_1, &access.lpSecurityDescriptor, nullptr) == 0) {
        return MOTECH_ERR_IO;
    }
    int rc = replace_file(path, data, size, &access);
    (void)LocalFree(access.lpSecurityDescriptor);
    return rc;
}

/** Tells whether a path names a server alone, which holds shares and is no folder to create. */
static bool names_server(const WidePath *path) {
    return starts_with(path->text, LONG_SHARE_PREFIX) &&
           wcschr(path->text + wcslen(LONG_SHARE_PREFIX), L'\\') == nullptr;
}

/** Creates one folder and accepts one that exists. */
static int win32_mkdir([[maybe_unused]] void *self, const char *path) {
    WidePath wide;
    if (widen(path, &wide) != ERROR_SUCCESS) {
        return MOTECH_ERR_IO;
    }
    if (names_server(&wide)) {
        return MOTECH_OK; /* making the folders of "//server/share" passes through it */
    }
    return CreateDirectoryW(wide.text, nullptr) != 0 || kind_of(&wide) == MOTECH_FS_DIR
               ? MOTECH_OK
               : MOTECH_ERR_IO;
}

/** Tells the two names that every folder holds for itself and its parent. */
static bool is_dots(const wchar_t *name) {
    return wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0;
}

/** Gives one found name to the callback in UTF-8 and passes over the dot names. */
static int offer_name(const wchar_t *name, MoTechFsNameFn fn, void *user) {
    if (is_dots(name)) {
        return MOTECH_OK;
    }
    char utf8[NAME_CAP];
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, utf8, NAME_CAP, nullptr,
                            nullptr) == 0) {
        return MOTECH_ERR_IO; /* half a surrogate pair has no UTF-8 name */
    }
    return fn(user, utf8);
}

/** Gives each name of a folder to the callback until it stops the listing. */
static int win32_list([[maybe_unused]] void *self, const char *dir, MoTechFsNameFn fn, void *user) {
    WidePath wide;
    DWORD error = widen(dir, &wide);
    if (error != ERROR_SUCCESS) {
        return open_status(error);
    }
    if (kind_of(&wide) == MOTECH_FS_SYMLINK) {
        return MOTECH_ERR_INVALID; /* the search would go through the link */
    }
    if (!enter(&wide, L"*")) {
        return MOTECH_ERR_IO;
    }
    WIN32_FIND_DATAW entry;
    HANDLE search = FindFirstFileW(wide.text, &entry);
    if (search == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        /* the root of an empty drive has no dot names, so not even the first search finds one */
        return error == ERROR_FILE_NOT_FOUND ? MOTECH_OK : open_status(error);
    }
    int rc = offer_name(entry.cFileName, fn, user);
    while (rc == MOTECH_OK && FindNextFileW(search, &entry) != 0) {
        rc = offer_name(entry.cFileName, fn, user);
    }
    if (rc == MOTECH_OK && GetLastError() != ERROR_NO_MORE_FILES) {
        rc = MOTECH_ERR_IO;
    }
    (void)FindClose(search);
    return rc;
}

/** Finds the first entry of a folder. Returns false when the folder cannot be read. */
static bool first_child(WidePath *folder, WIN32_FIND_DATAW *child, bool *found) {
    size_t len = folder->len;
    if (!enter(folder, L"*")) {
        return false;
    }
    HANDLE search = FindFirstFileW(folder->text, child);
    cut(folder, len);
    if (search == INVALID_HANDLE_VALUE) {
        return false;
    }
    *found = true;
    while (*found && is_dots(child->cFileName)) {
        *found = FindNextFileW(search, child) != 0;
    }
    bool ok = *found || GetLastError() == ERROR_NO_MORE_FILES;
    (void)FindClose(search);
    return ok;
}

/** Goes down to the first entry when the path is a folder that holds one, never through a link. */
static bool descend(WidePath *path, DWORD attributes, bool *below) {
    *below = false;
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return true;
    }
    WIN32_FIND_DATAW child;
    if (!first_child(path, &child, below)) {
        return false;
    }
    return !*below || enter(path, child.cFileName);
}

/**
 * Removes everything below a path and the path itself, without recursion.
 * It goes down to the first entry until nothing lies below, removes that and goes one folder up.
 */
static bool remove_tree(WidePath *path) {
    size_t root = path->len;
    for (;;) {
        DWORD attributes = GetFileAttributesW(path->text);
        bool below = false;
        if (attributes == INVALID_FILE_ATTRIBUTES || !descend(path, attributes, &below)) {
            return false;
        }
        if (below) {
            continue;
        }
        if (!remove_one(path, attributes)) {
            return false;
        }
        if (path->len == root) {
            return true;
        }
        leave(path, root);
    }
}

/** Counts the names of a wide path, where "." and the space between two separators are none. */
static size_t count_names(const wchar_t *rest) {
    size_t count = 0;
    while (*rest != 0) {
        size_t n = wcscspn(rest, L"\\");
        count += n > 0 && !(n == 1 && rest[0] == L'.') ? 1U : 0U;
        rest += n;
        rest += *rest != 0 ? 1 : 0;
    }
    return count;
}

/** Tells whether a widened path is a drive, a volume or a share with nothing below it. */
static bool is_disk_root(const WidePath *path) {
    size_t share = wcslen(LONG_SHARE_PREFIX);
    if (_wcsnicmp(path->text, LONG_SHARE_PREFIX, share) == 0) {
        return count_names(path->text + share) <= 2; /* the server and the share */
    }
    return count_names(path->text + wcslen(LONG_PREFIX)) <= 1;
}

bool motech_fs_is_root(const char *path);

/**
 * Tells whether a path names a root. It is no part of the public API: test_fs declares it too, to
 * check every spelling without giving an existing root to a removal.
 */
bool motech_fs_is_root(const char *path) {
    WidePath wide;
    return path != nullptr && widen(path, &wide) == ERROR_SUCCESS && is_disk_root(&wide);
}

/** Removes a file, a link or a whole folder and never enters the target of a link. */
static int win32_remove_all([[maybe_unused]] void *self, const char *path) {
    if (names_no_entry(path) || aliased(path)) {
        return MOTECH_ERR_INVALID; /* it would hit the current folder, one above or another name */
    }
    WidePath wide;
    DWORD error = widen(path, &wide);
    if (error == ERROR_SUCCESS && is_disk_root(&wide)) {
        return MOTECH_ERR_INVALID; /* a root would take the whole drive or share with it */
    }
    if (error == ERROR_SUCCESS && GetFileAttributesW(wide.text) == INVALID_FILE_ATTRIBUTES) {
        error = GetLastError();
    }
    if (error != ERROR_SUCCESS) {
        /* only an absent path is already removed */
        return open_status(error) == MOTECH_ERR_NOT_FOUND ? MOTECH_OK : MOTECH_ERR_IO;
    }
    return remove_tree(&wide) ? MOTECH_OK : MOTECH_ERR_IO;
}

const MoTechFs *motech_fs_host(void) {
    static const MoTechFs table = {
        .kind = win32_kind,
        .read = win32_read,
        .write = win32_write,
        .mkdir = win32_mkdir,
        .list = win32_list,
        .remove_all = win32_remove_all,
        .write_private = win32_write_private,
        .move = win32_move,
    };
    return &table;
}

/** An open file: its handle and its size. */
struct MoTechFileView {
    HANDLE file;
    uint64_t size;
};

int motech_file_view_open(const char *path, [[maybe_unused]] bool map, MoTechFileView **out) {
    if (path == nullptr || out == nullptr) {
        return MOTECH_ERR_INVALID;
    }
    WidePath wide;
    DWORD error = widen(path, &wide);
    if (error != ERROR_SUCCESS) {
        return open_status(error);
    }
    MoTechFileView *view = (MoTechFileView *)calloc(1, sizeof *view);
    if (view == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    view->file =
        CreateFileW(wide.text, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    LARGE_INTEGER size;
    if (view->file == INVALID_HANDLE_VALUE || !GetFileSizeEx(view->file, &size)) {
        int status = open_status(GetLastError());
        motech_file_view_close(view);
        return status;
    }
    view->size = (uint64_t)size.QuadPart;
    *out = view;
    return MOTECH_OK;
}

void motech_file_view_close(MoTechFileView *view) {
    if (view == nullptr) {
        return;
    }
    if (view->file != INVALID_HANDLE_VALUE) {
        (void)CloseHandle(view->file);
    }
    free(view);
}

uint64_t motech_file_view_size(const MoTechFileView *view) {
    return view->size;
}

/* Windows reads every range from the disk and maps nothing. */
const uint8_t *motech_file_view_bytes([[maybe_unused]] const MoTechFileView *view) {
    return nullptr;
}

int motech_file_view_read(const MoTechFileView *view, uint64_t at, void *out, size_t size) {
    if (view == nullptr || at > view->size || size > view->size - at) {
        return MOTECH_ERR_INVALID;
    }
    uint8_t *to = (uint8_t *)out;
    for (size_t done = 0; done < size;) {
        uint64_t from = at + done;
        OVERLAPPED place = {.Offset = (DWORD)from, .OffsetHigh = (DWORD)(from >> SIZE_WORD_BITS)};
        DWORD part = size - done > CHUNK_BYTES ? CHUNK_BYTES : (DWORD)(size - done);
        DWORD got = 0;
        if (!ReadFile(view->file, to + done, part, &got, &place) || got == 0) {
            return MOTECH_ERR_IO;
        }
        done += got;
    }
    return MOTECH_OK;
}
