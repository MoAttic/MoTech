#include "check.h"
#include "motech/light_lists.h"

/*
 * Lists come back from their rows as they went in, equal ones share a place, and no count of lists
 * or of numbers in one is the last.
 */

enum : uint32_t { LISTS = 3000, LONGEST = 700 };

/* Number `i` of list number `list`. No two lists start alike. */
static float number_of(uint32_t list, uint32_t i) {
    return (float)(list + i * 3u);
}

static uint32_t length_of(uint32_t list) {
    return list % 23u + 1u;
}

static void fill(float *values, uint32_t list, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        values[i] = number_of(list, i);
    }
}

/* Counts the numbers of a list that its rows do not hold, and what follows it in its last row that
 * is not zero. */
static uint32_t wrong_in(const float *rows, uint32_t row, uint32_t list, uint32_t count) {
    uint32_t wrong = 0;
    const uint32_t end = (count + 3u) / 4u * 4u;
    for (uint32_t i = 0; i < end; i++) {
        const float wanted = i < count ? number_of(list, i) : 0.0f;
        wrong += rows[row * 4u + i] == wanted ? 0u : 1u;
    }
    return wrong;
}

/* Thousands of lists of 1 to 23 numbers, then each of them once more. */
static void test_many(MoTechLightLists *lists) {
    static uint32_t row_of[LISTS];
    float values[32] = {0};
    size_t rows_wanted = 0;
    for (uint32_t list = 0; list < LISTS; list++) {
        fill(values, list, length_of(list));
        CHECK_EQ(motech_light_lists_add(lists, values, length_of(list), &row_of[list]), MOTECH_OK);
        CHECK_EQ(row_of[list], rows_wanted);
        rows_wanted += (length_of(list) + 3u) / 4u;
    }
    for (uint32_t list = 0; list < LISTS; list++) {
        uint32_t again = UINT32_MAX;
        fill(values, list, length_of(list));
        CHECK_EQ(motech_light_lists_add(lists, values, length_of(list), &again), MOTECH_OK);
        CHECK_EQ(again, row_of[list]);
    }
    size_t count = 0;
    const float *rows = motech_light_lists_rows(lists, &count);
    CHECK_EQ(count, rows_wanted);
    uint32_t wrong = 0;
    for (uint32_t list = 0; list < LISTS; list++) {
        wrong += wrong_in(rows, row_of[list], list, length_of(list));
    }
    CHECK_EQ(wrong, 0u);
}

/* One list longer than any uniform block would hold. */
static void test_long(MoTechLightLists *lists) {
    static float values[LONGEST];
    fill(values, 5, LONGEST);
    uint32_t row = UINT32_MAX;
    CHECK_EQ(motech_light_lists_add(lists, values, LONGEST, &row), MOTECH_OK);
    size_t count = 0;
    const float *rows = motech_light_lists_rows(lists, &count);
    CHECK_EQ(count, (size_t)LONGEST / 4u);
    CHECK_EQ(wrong_in(rows, row, 5, LONGEST), 0u);
}

/* A list that starts as another does, or ends in the zeros that fill a row, is a list of its own.
 */
static void test_alike(MoTechLightLists *lists) {
    static const float three[4] = {1.0f, 2.0f, 3.0f, 0.0f};
    uint32_t shorter = 9, longer = 9, again = 9;
    CHECK_EQ(motech_light_lists_add(lists, three, 3, &shorter), MOTECH_OK);
    CHECK_EQ(motech_light_lists_add(lists, three, 4, &longer), MOTECH_OK);
    CHECK_EQ(motech_light_lists_add(lists, three, 3, &again), MOTECH_OK);
    CHECK(shorter != longer);
    CHECK_EQ(again, shorter);
}

static void test_empty(MoTechLightLists *lists) {
    size_t count = 7;
    CHECK(motech_light_lists_rows(lists, &count) == nullptr);
    CHECK_EQ(count, 0u);
    const float value = 1.0f;
    uint32_t row = 7;
    CHECK_EQ(motech_light_lists_add(lists, &value, 0, &row), MOTECH_OK);
    CHECK_EQ(row, 0u);
    CHECK(motech_light_lists_rows(lists, &count) == nullptr);
}

/* A refused call leaves what it would write. */
static void test_refusals(MoTechLightLists *lists) {
    const float value = 1.0f;
    uint32_t row = 7;
    CHECK_EQ(motech_light_lists_create(nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_light_lists_add(nullptr, &value, 1, &row), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_light_lists_add(lists, nullptr, 1, &row), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_light_lists_add(lists, &value, 1, nullptr), MOTECH_ERR_INVALID);
    CHECK_EQ(motech_light_lists_add(lists, &value, ((size_t)1 << 26u) + 1u, &row), MOTECH_ERR_FULL);
    CHECK_EQ(row, 7u);
}

int main(void) {
    test_begin();
    MoTechLightLists *lists = nullptr;
    CHECK_EQ(motech_light_lists_create(&lists), MOTECH_OK);
    test_empty(lists);
    test_refusals(lists);
    /* Each picture starts empty, in the memory of the one before. */
    test_many(lists);
    motech_light_lists_begin(lists);
    test_many(lists);
    motech_light_lists_begin(lists);
    test_long(lists);
    motech_light_lists_begin(lists);
    test_alike(lists);
    motech_light_lists_begin(lists);
    test_empty(lists);
    motech_light_lists_destroy(lists);
    motech_light_lists_destroy(nullptr);
    return test_finish();
}
