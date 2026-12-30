#ifndef MOTECH_GLB_H
#define MOTECH_GLB_H

#include <stddef.h>
#include <stdint.h>

#include "json_place.h"

/* The container of a glTF binary file and the numbers in it. */

/** An open glb file: its document and its binary part, which stays with the caller. */
typedef struct MoTechGlb {
    MoTechJsonFile file;
    const uint8_t *bytes;
    size_t size;
} MoTechGlb;

/** The numbers of one accessor. */
typedef struct MoTechGlbNumbers {
    const uint8_t *at;
    size_t count;   /* elements */
    size_t stride;  /* bytes from one element to the next */
    uint32_t width; /* numbers of an element */
    uint32_t form;  /* the component type of glTF */
    bool normalized;
} MoTechGlbNumbers;

/** Takes a file apart. A refusal leaves nothing to close. */
[[nodiscard]] int motech_glb_open(const void *bytes, size_t size, MoTechGlb *out);
/** Frees the nodes of the document. */
void motech_glb_close(MoTechGlb *glb);
/** The node of an entry of a list at the top of the document, or MOTECH_JSON_NONE. */
uint32_t motech_glb_entry(const MoTechGlb *glb, const char *list, int64_t index);
/** Reads a member that is an index into a list at the top of the document. */
[[nodiscard]] bool motech_glb_index(const MoTechGlb *glb, uint32_t object, const char *name,
                                    const char *list, int64_t *out);
/** Opens the accessor of an index. Every number of it lies inside the file. */
[[nodiscard]] int motech_glb_numbers(const MoTechGlb *glb, int64_t accessor, MoTechGlbNumbers *out);
/** Reads one number of an element as a float. A normalized one comes back from -1 to 1. */
float motech_glb_float(const MoTechGlbNumbers *numbers, size_t element, uint32_t part);
/** Reads one whole number of an element, 0 for a form that holds none. */
uint32_t motech_glb_whole(const MoTechGlbNumbers *numbers, size_t element, uint32_t part);

#endif
