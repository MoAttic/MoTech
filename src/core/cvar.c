#include "motech/cvar.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>

#include "internal.h"

constexpr int DECIMAL_BASE = 10;
constexpr size_t ENTRIES_FIRST_CAP = 16;
constexpr size_t OBSERVERS_FIRST_CAP = 8;

/** A cvar with the strings it owns and its validator. */
typedef struct Entry {
    MoTechCvar pub;
    char *name;
    char *string;
    char *reset;
    MoTechCvarValidateFn validate;
    void *validate_user;
} Entry;

/** A callback that hears about cvar changes. */
typedef struct Observer {
    char *name; /* nullptr observes every cvar */
    MoTechCvarObserverFn fn;
    void *user;
} Observer;

/** The cvars, their observers and the deferral of simulation changes. */
struct MoTechCvarRegistry {
    Entry **items;
    size_t count;
    size_t cap;
    Observer *observers;
    size_t observer_count;
    size_t observer_cap;
    int notifying; /* depth of running notifications */
    MoTechCvarDeferFn defer;
    void *defer_user;
};

/** Reads the integer and float values from the string, held finite and in range. */
static void parse_numbers(Entry *e) {
    int64_t n = strtoll(e->string, nullptr, DECIMAL_BASE);
    if (n > INT32_MAX) {
        n = INT32_MAX;
    } else if (n < INT32_MIN) {
        n = INT32_MIN;
    }
    e->pub.integer = (int32_t)n;
    float v = strtof(e->string, nullptr);
    if (isnan(v)) {
        v = 0.0f;
    } else if (isinf(v)) {
        v = v > 0.0f ? FLT_MAX : -FLT_MAX;
    }
    e->pub.value = v;
}

/** Returns the entry of a name, ignoring case, or nullptr. */
static Entry *lookup(const MoTechCvarRegistry *r, const char *name) {
    if (!r || !name) {
        return nullptr;
    }
    for (size_t i = 0; i < r->count; i++) {
        if (motech_strcasecmp(r->items[i]->name, name) == 0) {
            return r->items[i];
        }
    }
    return nullptr;
}

/** Removes the observer slots that were cleared and keeps the order of the rest. */
static void compact_observers(MoTechCvarRegistry *r) {
    size_t kept = 0;
    for (size_t i = 0; i < r->observer_count; i++) {
        if (r->observers[i].fn) {
            r->observers[kept++] = r->observers[i];
        } else {
            free(r->observers[i].name);
        }
    }
    r->observer_count = kept;
}

/** Calls every observer of a changed cvar with its old value. */
static void notify(MoTechCvarRegistry *r, const Entry *e, const char *old_value) {
    size_t n = r->observer_count; /* observers added by a callback wait for the next change */
    r->notifying++;
    for (size_t i = 0; i < n; i++) {
        MoTechCvarObserverFn fn = r->observers[i].fn;
        void *user = r->observers[i].user;
        const char *want = r->observers[i].name;
        bool wanted = fn != nullptr;
        if (wanted) {
            wanted = !want || motech_strcasecmp(want, e->name) == 0;
        }
        if (wanted) {
            fn(user, &e->pub, old_value);
        }
    }
    r->notifying--;
    if (r->notifying == 0) {
        compact_observers(r);
    }
}

/** Stores a new value and notifies observers, doing nothing when it is unchanged. */
static int assign(MoTechCvarRegistry *r, Entry *e, const char *value) {
    if (strcmp(e->string, value) == 0) {
        return MOTECH_OK;
    }
    char *copy = motech_strdup(value);
    if (!copy) {
        return MOTECH_ERR_NOMEM;
    }
    char *old = e->string;
    e->string = copy;
    e->pub.string = copy;
    e->pub.modified = 1;
    parse_numbers(e);
    notify(r, e, old);
    free(old);
    return MOTECH_OK;
}

bool motech_cvar_name_valid(const char *name) {
    if (!name || !*name) {
        return false;
    }
    for (const char *p = name; *p; p++) {
        char c = *p;
        bool lower = c >= 'a' && c <= 'z';
        bool upper = c >= 'A' && c <= 'Z';
        bool digit = c >= '0' && c <= '9';
        bool letter_or_digit = lower || upper || digit;
        int ok = letter_or_digit || c == '_' || c == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

MoTechCvarRegistry *motech_cvar_registry_create(void) {
    return (MoTechCvarRegistry *)calloc(1, sizeof(MoTechCvarRegistry));
}

void motech_cvar_registry_destroy(MoTechCvarRegistry *r) {
    if (!r) {
        return;
    }
    for (size_t i = 0; i < r->count; i++) {
        Entry *e = r->items[i];
        free(e->name);
        free(e->string);
        free(e->reset);
        free(e);
    }
    for (size_t i = 0; i < r->observer_count; i++) {
        free(r->observers[i].name);
    }
    free(r->observers);
    free((void *)r->items);
    free(r);
}

/** Makes an entry that holds its default, or returns null without memory. */
static Entry *entry_new(const char *name, const char *def, uint32_t flags) {
    Entry *e = (Entry *)calloc(1, sizeof(Entry));
    if (!e) {
        return nullptr;
    }
    e->name = motech_strdup(name);
    e->string = motech_strdup(def);
    e->reset = motech_strdup(def);
    if (!e->name || !e->string || !e->reset) {
        free(e->name);
        free(e->string);
        free(e->reset);
        free(e);
        return nullptr;
    }
    e->pub.name = e->name;
    e->pub.string = e->string;
    e->pub.reset = e->reset;
    e->pub.flags = flags;
    parse_numbers(e);
    return e;
}

const MoTechCvar *motech_cvar_register(MoTechCvarRegistry *r, const char *name, const char *def,
                                       uint32_t flags) {
    if (!r || !def || !motech_cvar_name_valid(name)) {
        return nullptr;
    }
    Entry *e = lookup(r, name);
    if (e) {
        char *reset = motech_strdup(def);
        if (!reset) {
            return nullptr;
        }
        free(e->reset);
        e->reset = reset;
        e->pub.reset = reset;
        e->pub.flags |= flags;
        return &e->pub;
    }
    if (r->count == r->cap) {
        size_t cap = r->cap ? r->cap * 2 : ENTRIES_FIRST_CAP;
        Entry **items = (Entry **)realloc((void *)r->items, cap * sizeof(Entry *));
        if (!items) {
            return nullptr;
        }
        r->items = items;
        r->cap = cap;
    }
    e = entry_new(name, def, flags);
    if (!e) {
        return nullptr;
    }
    r->items[r->count++] = e;
    return &e->pub;
}

const MoTechCvar *motech_cvar_find(const MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    return e ? &e->pub : nullptr;
}

int motech_cvar_set_force(MoTechCvarRegistry *r, const char *name, const char *value) {
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (!value) {
        return MOTECH_ERR_INVALID;
    }
    if (e->validate && !e->validate(e->validate_user, value)) {
        return MOTECH_ERR_INVALID;
    }
    if ((e->pub.flags & MOTECH_CVAR_SIMULATION) != 0 && r->defer) {
        int rc = r->defer(r->defer_user, e->name, value);
        if (rc != 1) {
            return rc;
        }
    }
    return assign(r, e, value);
}

void motech_cvar_set_deferral(MoTechCvarRegistry *r, MoTechCvarDeferFn fn, void *user) {
    if (r) {
        r->defer = fn;
        r->defer_user = user;
    }
}

int motech_cvar_set_validator(MoTechCvarRegistry *r, const char *name, MoTechCvarValidateFn fn,
                              void *user) {
    if (!r) {
        return MOTECH_ERR_INVALID;
    }
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (fn && !fn(user, e->string)) {
        return MOTECH_ERR_INVALID;
    }
    e->validate = fn;
    e->validate_user = fn ? user : nullptr;
    return MOTECH_OK;
}

int motech_cvar_set(MoTechCvarRegistry *r, const char *name, const char *value) {
    Entry *e = lookup(r, name);
    if (e && (e->pub.flags & MOTECH_CVAR_READONLY)) {
        return MOTECH_ERR_READONLY;
    }
    return motech_cvar_set_force(r, name, value);
}

int motech_cvar_reset(MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    if (!e) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (e->pub.flags & MOTECH_CVAR_READONLY) {
        return MOTECH_ERR_READONLY;
    }
    return motech_cvar_set_force(r, name, e->reset);
}

/** Returns the observer with this name, callback and user pointer, or nullptr. */
static Observer *find_observer(MoTechCvarRegistry *r, const char *name, MoTechCvarObserverFn fn,
                               void *user) {
    for (size_t i = 0; i < r->observer_count; i++) {
        Observer *o = &r->observers[i];
        bool same_name = name ? (o->name && motech_strcasecmp(o->name, name) == 0) : !o->name;
        if (o->fn == fn && o->user == user && same_name) {
            return o;
        }
    }
    return nullptr;
}

int motech_cvar_observe(MoTechCvarRegistry *r, const char *name, MoTechCvarObserverFn fn,
                        void *user) {
    if (!r || !fn) {
        return MOTECH_ERR_INVALID;
    }
    if (name && !lookup(r, name)) {
        return MOTECH_ERR_NOT_FOUND;
    }
    if (find_observer(r, name, fn, user)) {
        return MOTECH_ERR_EXISTS;
    }
    if (r->observer_count == r->observer_cap) {
        size_t cap = r->observer_cap ? r->observer_cap * 2 : OBSERVERS_FIRST_CAP;
        Observer *grown = (Observer *)realloc(r->observers, cap * sizeof(Observer));
        if (!grown) {
            return MOTECH_ERR_NOMEM;
        }
        r->observers = grown;
        r->observer_cap = cap;
    }
    char *copy = name ? motech_strdup(name) : nullptr;
    if (name && !copy) {
        return MOTECH_ERR_NOMEM;
    }
    r->observers[r->observer_count++] = (Observer){copy, fn, user};
    return MOTECH_OK;
}

int motech_cvar_unobserve(MoTechCvarRegistry *r, const char *name, MoTechCvarObserverFn fn,
                          void *user) {
    if (!r || !fn) {
        return MOTECH_ERR_INVALID;
    }
    Observer *o = find_observer(r, name, fn, user);
    if (!o) {
        return MOTECH_ERR_NOT_FOUND;
    }
    o->fn = nullptr; /* a running notification still walks the slot */
    if (r->notifying == 0) {
        compact_observers(r);
    }
    return MOTECH_OK;
}

void motech_cvar_clear_modified(MoTechCvarRegistry *r, const char *name) {
    Entry *e = lookup(r, name);
    if (e) {
        e->pub.modified = 0;
    }
}

size_t motech_cvar_count(const MoTechCvarRegistry *r) {
    return r ? r->count : 0;
}

void motech_cvar_each(const MoTechCvarRegistry *r, MoTechCvarVisitFn fn, void *user) {
    if (!r || !fn) {
        return;
    }
    for (size_t i = 0; i < r->count; i++) {
        fn(user, &r->items[i]->pub);
    }
}
