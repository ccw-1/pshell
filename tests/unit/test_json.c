#include "pshell/json_simple.h"
#include <stdio.h>
#include <string.h>

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) do { printf("Testing %s... ", name); fflush(stdout); } while (0)
#define PASS() do { printf("PASS\n"); tests_passed++; } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); tests_failed++; return 1; } while (0)

/* Decode a JSON string literal and compare with expected bytes */
static int string_equals(const char *json, const char *expected) {
    json_value_t *v = json_parse(json);
    if (!v) return 0;
    const char *s = json_get_string(v);
    int ok = s && strcmp(s, expected) == 0;
    json_free(v);
    return ok;
}

int main(void) {
    printf("=== JSON Tests ===\n\n");

    TEST("unicode_escapes");
    if (!string_equals("\"A\\u00e9\"", "A\xc3\xa9")) FAIL("BMP escape");
    if (!string_equals("\"\\ud83d\\ude00\"", "\xf0\x9f\x98\x80")) FAIL("surrogate pair");
    if (!string_equals("\"\\ud83d\"", "\xef\xbf\xbd")) FAIL("unpaired high surrogate");
    if (!string_equals("\"\\ude00\"", "\xef\xbf\xbd")) FAIL("unpaired low surrogate");
    if (!string_equals("\"\\uZZZZ\"", "uZZZZ")) FAIL("invalid hex escape");
    PASS();

    TEST("int_range");
    json_value_t *v = json_parse("{\"a\":42,\"big\":1e999,\"huge\":99999999999}");
    if (!v) FAIL("parse failed");
    if (json_object_get_int(v, "a", -1) != 42) { json_free(v); FAIL("normal int"); }
    if (json_object_get_int(v, "big", -7) != -7) { json_free(v); FAIL("infinity int"); }
    if (json_object_get_int(v, "huge", -7) != -7) { json_free(v); FAIL("out of range int"); }
    json_free(v);
    PASS();

    printf("\n=== Results ===\nPassed: %d\nFailed: %d\n", tests_passed, tests_failed);
    return tests_failed > 0 ? 1 : 0;
}
