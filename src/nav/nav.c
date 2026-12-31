#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "motech/nav.h"
#include "motech/pack.h"
#include "internal.h"

/**
 * The file: magic, u32 version, u32 header size, the collision digest, bake facts, u32 tile count,
 * u32 tile size and the Detour tile. All numbers are little endian.
 */
enum {
    FILE_VERSION = 1,
    FILE_HEADER = 136,
    AT_VERSION = 4,
    AT_HEADER = 8,
    AT_DIGEST = 12,
    AT_RADIUS = 104,
    AT_HEIGHT = 108,
    AT_TILES = 132,
    AT_TILE = 140
};
/** The Detour tile of version 7: its header, then sections aligned to four bytes. */
enum {
    TILE_MAGIC = 0x444E4156,
    TILE_VERSION = 7,
    TILE_HEADER = 100,
    AT_COUNTS = 24,
    ALIGN = 4,
    VERT_BYTES = 12,
    POLY_BYTES = 32,
    LINK_BYTES = 12,
    DETAIL_BYTES = 12,
    TRI_BYTES = 4,
    NODE_BYTES = 16,
    CON_BYTES = 36
};
/** Fields and limits of one polygon record and of one off mesh connection record. */
enum {
    AT_POLY_VERTS = 4,
    AT_POLY_NEIS = 16,
    AT_POLY_FLAGS = 28,
    AT_POLY_COUNT = 30,
    AT_POLY_AREA = 31,
    AT_CON_END = 12,
    AT_CON_POLY = 28,
    AT_CON_FLAGS = 30,
    MIN_VERTS = 3,
    MAX_INDEX = 0xFFFF,
    AXES = 3
};

/* Bit fields and shifts, unsigned so that no bit operation is signed. */
static constexpr uint32_t AREA_MASK = 0x3F;
static constexpr uint32_t TYPE_SHIFT = 6;
static constexpr uint32_t EXTERNAL_EDGE = 0x8000;
static constexpr uint32_t BOTH_WAYS = 1;
static constexpr uint32_t BYTE_BITS = 8;

/** The counts of a tile header, in file order. */
enum {
    N_POLYS,
    N_VERTS,
    N_LINKS,
    N_DETAILS,
    N_DETAIL_VERTS,
    N_DETAIL_TRIS,
    N_NODES,
    N_CONS,
    N_BASE,
    N_COUNT
};

/* Bake snap reach of a link end: sideways, down and up in metres. */
static const MoTechNavReach LINK_REACH = {1.0F, 2.0F, 0.5F};

/** The sections of a checked tile. */
typedef struct Tile {
    uint32_t n[N_COUNT];
    const uint8_t *verts, *polys, *cons;
} Tile;

/** Reads a little endian 16 bit number. */
static uint32_t le16(const uint8_t *at) {
    return (uint32_t)at[0] | ((uint32_t)at[1] << BYTE_BITS);
}

/** Reads a little endian 32 bit number. */
static uint32_t le32(const uint8_t *at) {
    return le16(at) | (le16(at + 2) << (2 * BYTE_BITS));
}

/** Reads three floats and tells whether all of them are finite. */
static bool read_vec3(const uint8_t *at, MoTechVec3 *out) {
    float f[AXES];
    for (size_t i = 0; i < AXES; i++) {
        uint32_t bits = le32(at + i * sizeof(float));
        memcpy(&f[i], &bits, sizeof(float));
    }
    *out = motech_vec3(f[0], f[1], f[2]);
    return isfinite(f[0]) && isfinite(f[1]) && isfinite(f[2]);
}

/** Checks the file header and the collision digest, then finds the tile bytes. */
static int check_file(const MoTechNavSource *s, const uint8_t **tile, size_t *size) {
    const uint8_t *d = s->nav;
    if (s->nav_size < AT_TILE || memcmp(d, "MTNV", AT_VERSION) != 0) {
        return MOTECH_ERR_FORMAT;
    }
    if (le32(d + AT_VERSION) != FILE_VERSION || le32(d + AT_HEADER) != FILE_HEADER) {
        return MOTECH_ERR_VERSION;
    }
    MoTechDigest digest;
    motech_pack_sha256(s->collision, s->collision_size, &digest);
    if (memcmp(d + AT_DIGEST, digest.bytes, sizeof(digest.bytes)) != 0) {
        return MOTECH_ERR_CONTRACT;
    }
    *tile = d + AT_TILE;
    *size = s->nav_size - AT_TILE;
    bool one = le32(d + AT_TILES) == 1 && le32(d + FILE_HEADER) == *size;
    return one && *size % ALIGN == 0 ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the agent size of the bake facts, whose values must be finite and not negative. */
static bool read_agent(const uint8_t *d, MoTechNavAgent *out) {
    uint32_t radius = le32(d + AT_RADIUS);
    uint32_t height = le32(d + AT_HEIGHT);
    memcpy(&out->radius, &radius, sizeof(out->radius));
    memcpy(&out->height, &height, sizeof(out->height));
    bool finite = isfinite(out->radius) && isfinite(out->height);
    return finite && out->radius >= 0.0F && out->height >= 0.0F;
}

/** Splits a tile into its sections, whose sizes must add up to the tile size. */
static int split_tile(const uint8_t *d, size_t size, Tile *t) {
    if (size < TILE_HEADER || le32(d) != TILE_MAGIC) {
        return MOTECH_ERR_FORMAT;
    }
    if (le32(d + ALIGN) != TILE_VERSION) {
        return MOTECH_ERR_VERSION;
    }
    for (size_t i = 0; i < N_COUNT; i++) {
        t->n[i] = le32(d + AT_COUNTS + i * ALIGN);
        if (t->n[i] > size) {
            return MOTECH_ERR_FORMAT;
        }
    }
    static const uint8_t width[N_BASE] = {POLY_BYTES, VERT_BYTES, LINK_BYTES, DETAIL_BYTES,
                                          VERT_BYTES, TRI_BYTES,  NODE_BYTES, CON_BYTES};
    static const uint8_t order[N_BASE] = {N_VERTS,        N_POLYS,       N_LINKS, N_DETAILS,
                                          N_DETAIL_VERTS, N_DETAIL_TRIS, N_NODES, N_CONS};
    const uint8_t *start[N_BASE];
    uint64_t at = TILE_HEADER;
    for (size_t i = 0; i < N_BASE; i++) {
        size_t of = order[i];
        start[of] = d + (at <= size ? at : size);
        uint64_t bytes = (uint64_t)t->n[of] * width[of];
        at += (bytes + ALIGN - 1) / ALIGN * ALIGN;
    }
    t->verts = start[N_VERTS];
    t->polys = start[N_POLYS];
    t->cons = start[N_CONS];
    bool counts = t->n[N_BASE] > 0 && t->n[N_POLYS] <= MAX_INDEX &&
                  (uint64_t)t->n[N_BASE] + t->n[N_CONS] == t->n[N_POLYS];
    return at == size && counts ? MOTECH_OK : MOTECH_ERR_FORMAT;
}

/** Reads the area of a polygon record whose type and flag bits must agree with it. */
static uint32_t poly_area(const uint8_t *row, uint32_t type) {
    uint32_t area = row[AT_POLY_AREA] & AREA_MASK;
    bool linked = area > 0 && area <= MOTECH_NAV_AREA_LAST;
    bool typed = (uint32_t)(row[AT_POLY_AREA] >> TYPE_SHIFT) == type;
    bool sound = linked && typed && le16(row + AT_POLY_FLAGS) == 1U << (area - 1);
    return sound ? area : 0;
}

/** Decodes one ground polygon. */
static bool read_poly(const Tile *t, uint32_t index, MoTechNavPoly *p) {
    const uint8_t *row = t->polys + (size_t)index * POLY_BYTES;
    uint32_t area = poly_area(row, 0);
    uint32_t count = row[AT_POLY_COUNT];
    bool unwalkable = area == 0 || ((unsigned)MOTECH_NAV_GROUND_AREAS & (1U << (area - 1U))) == 0;
    if (unwalkable || count < MIN_VERTS || count > MOTECH_NAV_MAX_VERTS) {
        return false;
    }
    p->area = (MoTechNavArea)area;
    p->vert_count = (int)count;
    for (size_t i = 0; i < count; i++) {
        uint32_t vert = le16(row + AT_POLY_VERTS + i * 2);
        uint32_t nei = le16(row + AT_POLY_NEIS + i * 2);
        bool open = nei != 0 && (nei & EXTERNAL_EDGE) == 0;
        bool stray = open && nei > t->n[N_BASE];
        if (vert >= t->n[N_VERTS] || stray ||
            !read_vec3(t->verts + (size_t)vert * VERT_BYTES, &p->verts[i])) {
            return false;
        }
        p->neighbours[i] = open ? (int)nei - 1 : -1;
    }
    return true;
}

/** Decodes one off mesh link and puts each end on its polygon. */
static bool read_link(const Tile *t, const MoTechNavMesh *mesh, uint32_t index, MoTechNavLink *l) {
    const uint8_t *con = t->cons + (size_t)index * CON_BYTES;
    uint32_t poly = le16(con + AT_CON_POLY);
    if (poly != t->n[N_BASE] + index) {
        return false;
    }
    uint32_t kind = poly_area(t->polys + (size_t)poly * POLY_BYTES, 1);
    bool both = (con[AT_CON_FLAGS] & BOTH_WAYS) != 0;
    bool unlinked = kind < MOTECH_NAV_LINK_JUMP || kind > MOTECH_NAV_LINK_DIVE;
    bool misdirected = unlinked || both == (kind == MOTECH_NAV_LINK_DROP);
    if (misdirected || !read_vec3(con, &l->start) || !read_vec3(con + AT_CON_END, &l->end)) {
        return false;
    }
    l->kind = (MoTechNavLinkKind)kind;
    MoTechNavSnap query = {l->start, LINK_REACH, MOTECH_NAV_GROUND_AREAS};
    MoTechNavPoint a;
    MoTechNavPoint b;
    if (motech_nav_snap(mesh, &query, &a) != MOTECH_OK) {
        return false;
    }
    query.point = l->end;
    if (motech_nav_snap(mesh, &query, &b) != MOTECH_OK) {
        return false;
    }
    l->start_poly = a.poly;
    l->end_poly = b.poly;
    return true;
}

/** Fills an allocated mesh from a split tile. */
static int decode(const Tile *t, MoTechNavMesh *mesh) {
    mesh->poly_count = (int)t->n[N_BASE];
    mesh->link_count = (int)t->n[N_CONS];
    mesh->polys = calloc(t->n[N_BASE], sizeof(*mesh->polys));
    mesh->links = calloc((size_t)t->n[N_CONS] + 1, sizeof(*mesh->links));
    if (!mesh->polys || !mesh->links) {
        return MOTECH_ERR_NOMEM;
    }
    for (uint32_t i = 0; i < t->n[N_BASE]; i++) {
        if (!read_poly(t, i, &mesh->polys[i])) {
            return MOTECH_ERR_FORMAT;
        }
    }
    for (uint32_t i = 0; i < t->n[N_CONS]; i++) {
        if (!read_link(t, mesh, i, &mesh->links[i])) {
            return MOTECH_ERR_FORMAT;
        }
    }
    return MOTECH_OK;
}

int motech_nav_load(const MoTechNavSource *source, MoTechNavMesh **out) {
    if (out) {
        *out = nullptr;
    }
    bool unset = !out || !source || !source->nav;
    if (unset || !source->collision || source->collision_size == 0) {
        return MOTECH_ERR_INVALID;
    }
    const uint8_t *bytes = nullptr;
    size_t size = 0;
    Tile tile = {0};
    int status = check_file(source, &bytes, &size);
    if (status == MOTECH_OK) {
        status = split_tile(bytes, size, &tile);
    }
    if (status != MOTECH_OK) {
        return status;
    }
    MoTechNavMesh *mesh = calloc(1, sizeof(*mesh));
    if (!mesh) {
        return MOTECH_ERR_NOMEM;
    }
    status = read_agent(source->nav, &mesh->agent) ? decode(&tile, mesh) : MOTECH_ERR_FORMAT;
    if (status != MOTECH_OK) {
        motech_nav_destroy(mesh);
        return status;
    }
    *out = mesh;
    return MOTECH_OK;
}

void motech_nav_destroy(MoTechNavMesh *mesh) {
    if (mesh) {
        free(mesh->polys);
        free(mesh->links);
        free(mesh);
    }
}

const MoTechNavAgent *motech_nav_agent(const MoTechNavMesh *mesh) {
    return mesh ? &mesh->agent : nullptr;
}

const MoTechNavPoly *motech_nav_poly(const MoTechNavMesh *mesh, int index) {
    return mesh && index >= 0 && index < mesh->poly_count ? &mesh->polys[index] : nullptr;
}

const MoTechNavLink *motech_nav_link(const MoTechNavMesh *mesh, int index) {
    return mesh && index >= 0 && index < mesh->link_count ? &mesh->links[index] : nullptr;
}
