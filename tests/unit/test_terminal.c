#include "pshell/vt100_parser.h"
#include "pshell/screen_buffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

static int tests_passed = 0;
static int tests_failed = 0;

#define TEST(name) \
    printf("Testing %s... ", name); \
    fflush(stdout);

#define PASS() \
    printf("PASS\n"); \
    tests_passed++;

#define FAIL(msg) \
    printf("FAIL: %s\n", msg); \
    tests_failed++; \
    return;

void test_vt100_parser_init(void) {
    TEST("vt100_parser_init");
    
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    
    assert(parser.state == VT100_STATE_NORMAL);
    assert(parser.param_count == 0);
    
    PASS();
}

void test_vt100_parse_printable(void) {
    TEST("vt100_parse_printable");
    
    vt100_parser_t parser;
    vt100_sequence_t seq;
    vt100_parser_init(&parser);
    
    bool result = vt100_parser_feed(&parser, 'A', &seq);
    
    if (!result) {
        FAIL("Expected sequence");
        return;
    }
    
    if (seq.type != VT100_SEQ_PRINT) {
        FAIL("Expected PRINT sequence");
        return;
    }
    
    if (seq.text[0] != 'A') {
        FAIL("Expected 'A'");
        return;
    }
    
    PASS();
}

void test_vt100_parse_cursor_up(void) {
    TEST("vt100_parse_cursor_up");
    
    vt100_parser_t parser;
    vt100_sequence_t seq;
    vt100_parser_init(&parser);
    
    const char *input = "\x1B[5A";  /* ESC [ 5 A */
    bool got_seq = false;
    
    for (int i = 0; input[i]; i++) {
        if (vt100_parser_feed(&parser, input[i], &seq)) {
            got_seq = true;
            break;
        }
    }
    
    if (!got_seq) {
        FAIL("No sequence parsed");
        return;
    }
    
    if (seq.type != VT100_SEQ_CURSOR_UP) {
        FAIL("Expected CURSOR_UP");
        return;
    }
    
    if (seq.params[0] != 5) {
        FAIL("Expected param 5");
        return;
    }
    
    PASS();
}

static bool parse_one_sequence(const char *input, vt100_sequence_t *seq) {
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    for (int i = 0; input[i]; i++) {
        if (vt100_parser_feed(&parser, input[i], seq)) {
            return true;
        }
    }
    return false;
}

void test_vt100_default_parameters(void) {
    TEST("vt100_default_parameters");

    vt100_sequence_t seq;

    if (!parse_one_sequence("\x1b[A", &seq) ||
        seq.type != VT100_SEQ_CURSOR_UP ||
        seq.param_count != 1 || seq.params[0] != 1) {
        FAIL("CSI A must default to one row");
        return;
    }

    if (!parse_one_sequence("\x1b[H", &seq) ||
        seq.type != VT100_SEQ_CURSOR_POS ||
        seq.param_count != 2 || seq.params[0] != 1 || seq.params[1] != 1) {
        FAIL("CSI H must default to 1;1");
        return;
    }

    if (!parse_one_sequence("\x1b[m", &seq) ||
        seq.type != VT100_SEQ_SGR || seq.param_count != 0) {
        FAIL("CSI m must keep an empty parameter list (SGR reset)");
        return;
    }

    if (!parse_one_sequence("\x1b[5A", &seq) ||
        seq.param_count != 1 || seq.params[0] != 5) {
        FAIL("CSI 5A must keep its explicit count");
        return;
    }

    PASS();
}

void test_vt100_parse_sgr(void) {
    TEST("vt100_parse_sgr");
    
    vt100_parser_t parser;
    vt100_sequence_t seq;
    vt100_parser_init(&parser);
    
    const char *input = "\x1B[1;31m";  /* ESC [ 1 ; 31 m (bold red) */
    bool got_seq = false;
    
    for (int i = 0; input[i]; i++) {
        if (vt100_parser_feed(&parser, input[i], &seq)) {
            got_seq = true;
            break;
        }
    }
    
    if (!got_seq) {
        FAIL("No sequence parsed");
        return;
    }
    
    if (seq.type != VT100_SEQ_SGR) {
        FAIL("Expected SGR");
        return;
    }
    
    if (seq.param_count != 2) {
        FAIL("Expected 2 params");
        return;
    }
    
    if (seq.params[0] != 1 || seq.params[1] != 31) {
        FAIL("Expected params 1, 31");
        return;
    }
    
    PASS();
}

void test_screen_buffer_create(void) {
    TEST("screen_buffer_create");
    
    screen_buffer_t *screen = screen_buffer_create(24, 80, 100);
    
    if (!screen) {
        FAIL("Failed to create screen buffer");
        return;
    }
    
    if (screen->rows != 24 || screen->cols != 80) {
        FAIL("Wrong dimensions");
        screen_buffer_destroy(screen);
        return;
    }
    
    screen_buffer_destroy(screen);
    PASS();
}

void test_screen_buffer_put_char(void) {
    TEST("screen_buffer_put_char");
    
    screen_buffer_t *screen = screen_buffer_create(24, 80, 100);
    if (!screen) {
        FAIL("Failed to create screen buffer");
        return;
    }
    
    /* Put some characters */
    screen_buffer_put_char(screen, 'H');
    screen_buffer_put_char(screen, 'e');
    screen_buffer_put_char(screen, 'l');
    screen_buffer_put_char(screen, 'l');
    screen_buffer_put_char(screen, 'o');
    
    /* Check cursor position */
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    
    if (row != 0 || col != 5) {
        FAIL("Wrong cursor position");
        screen_buffer_destroy(screen);
        return;
    }
    
    /* Check content */
    char line[256];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    
    if (strncmp(line, "Hello", 5) != 0) {
        FAIL("Wrong content");
        screen_buffer_destroy(screen);
        return;
    }
    
    screen_buffer_destroy(screen);
    PASS();
}

void test_screen_buffer_cursor_movement(void) {
    TEST("screen_buffer_cursor_movement");
    
    screen_buffer_t *screen = screen_buffer_create(24, 80, 100);
    if (!screen) {
        FAIL("Failed to create screen buffer");
        return;
    }
    
    /* Move cursor */
    screen_buffer_set_cursor(screen, 5, 10);
    
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    
    if (row != 5 || col != 10) {
        FAIL("Wrong cursor position after set");
        screen_buffer_destroy(screen);
        return;
    }
    
    /* Move up */
    screen_buffer_cursor_up(screen, 2);
    screen_buffer_get_cursor(screen, &row, &col);
    
    if (row != 3 || col != 10) {
        FAIL("Wrong cursor position after up");
        screen_buffer_destroy(screen);
        return;
    }
    
    /* Move forward */
    screen_buffer_cursor_forward(screen, 5);
    screen_buffer_get_cursor(screen, &row, &col);
    
    if (row != 3 || col != 15) {
        FAIL("Wrong cursor position after forward");
        screen_buffer_destroy(screen);
        return;
    }
    
    screen_buffer_destroy(screen);
    PASS();
}

void test_screen_buffer_erase(void) {
    TEST("screen_buffer_erase");
    
    screen_buffer_t *screen = screen_buffer_create(24, 80, 100);
    if (!screen) {
        FAIL("Failed to create screen buffer");
        return;
    }
    
    /* Fill first line */
    for (int i = 0; i < 10; i++) {
        screen_buffer_put_char(screen, 'X');
    }
    
    /* Erase from cursor to end of line */
    screen_buffer_set_cursor(screen, 0, 5);
    screen_buffer_erase_line(screen, 0);
    
    /* Check that first 5 chars are still there */
    char line[256];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    
    if (strncmp(line, "XXXXX", 5) != 0) {
        FAIL("First 5 chars should remain");
        screen_buffer_destroy(screen);
        return;
    }
    
    /* Check that rest is cleared */
    for (int i = 5; i < 10; i++) {
        if (line[i] != ' ') {
            FAIL("Rest should be cleared");
            screen_buffer_destroy(screen);
            return;
        }
    }
    
    screen_buffer_destroy(screen);
    PASS();
}

void test_screen_buffer_process_sequence(void) {
    TEST("screen_buffer_process_sequence");
    
    screen_buffer_t *screen = screen_buffer_create(24, 80, 100);
    if (!screen) {
        FAIL("Failed to create screen buffer");
        return;
    }
    
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    
    /* Parse and process "Hello\n" */
    const char *input = "Hello\n";
    vt100_sequence_t seq;
    
    for (int i = 0; input[i]; i++) {
        if (vt100_parser_feed(&parser, input[i], &seq)) {
            screen_buffer_process_sequence(screen, &seq);
        }
    }
    
    /* Check content */
    char line[256];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    
    if (strncmp(line, "Hello", 5) != 0) {
        FAIL("Wrong content");
        screen_buffer_destroy(screen);
        return;
    }
    
    /* Check cursor moved to next line */
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    
    if (row != 1) {
        FAIL("Cursor should be on line 1");
        screen_buffer_destroy(screen);
        return;
    }
    
    screen_buffer_destroy(screen);
    PASS();
}

/* Feed text through the parser into the screen */
static void feed_text(screen_buffer_t *screen, vt100_parser_t *parser, const char *text) {
    vt100_sequence_t seq;
    for (int i = 0; text[i]; i++) {
        if (vt100_parser_feed(parser, text[i], &seq)) {
            screen_buffer_process_sequence(screen, &seq);
        }
    }
}

static int scrollback_line_starts(const screen_buffer_t *screen, int idx, const char *prefix) {
    const char_cell_t *cells = screen_buffer_get_scrollback_line(screen, idx);
    if (!cells) return 0;
    for (size_t i = 0; prefix[i]; i++) {
        if (cells[i].ch != prefix[i]) return 0;
    }
    return 1;
}

/* Regression: widening the screen used to leave the scrollback allocated for
 * the old width, so later scrolled-off lines overflowed the heap (daemon
 * segfault after `pshellctl attach` resized the session). Run under ASAN. */
void test_screen_buffer_resize_scrollback(void) {
    TEST("screen_buffer_resize_scrollback");
    
    screen_buffer_t *screen = screen_buffer_create(5, 10, 20);
    if (!screen) {
        FAIL("Failed to create screen buffer");
    }
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    
    char buf[32];
    for (int i = 0; i < 12; i++) {
        snprintf(buf, sizeof(buf), "L%02d\r\n", i);
        feed_text(screen, &parser, buf);
    }
    int used_before = screen->scrollback_used;
    if (used_before <= 0 || used_before >= 20) {
        screen_buffer_destroy(screen);
        FAIL("Unexpected scrollback_used before resize");
    }
    
    if (screen_buffer_resize(screen, 8, 40) != 0) {
        screen_buffer_destroy(screen);
        FAIL("Resize failed");
    }
    if (screen->scrollback_used != used_before ||
        !scrollback_line_starts(screen, 0, "L00")) {
        screen_buffer_destroy(screen);
        FAIL("Scrollback content lost or reordered by resize");
    }
    
    /* Wrap the (now wider) scrollback several times */
    for (int i = 12; i < 100; i++) {
        snprintf(buf, sizeof(buf), "L%02d\r\n", i);
        feed_text(screen, &parser, buf);
    }
    if (screen->scrollback_used != 20) {
        screen_buffer_destroy(screen);
        FAIL("Scrollback should be full");
    }
    /* Newest scrolled-off line: 100 lines fed, 8 rows on screen (last row is the empty cursor row) */
    if (!scrollback_line_starts(screen, 19, "L92")) {
        screen_buffer_destroy(screen);
        FAIL("Newest scrollback line wrong");
    }
    
    /* Shrinking must keep order and not overflow either */
    if (screen_buffer_resize(screen, 4, 6) != 0 ||
        !scrollback_line_starts(screen, 19, "L92") ||
        !scrollback_line_starts(screen, 0, "L73")) {
        screen_buffer_destroy(screen);
        FAIL("Shrink broke scrollback");
    }
    for (int i = 0; i < 50; i++) {
        feed_text(screen, &parser, "xy\r\n");
    }
    
    screen_buffer_destroy(screen);
    PASS();
}
/* Multi-line scroll (CSI n S) must save every line that leaves the screen,
 * not just the first one. */
void test_scroll_up_multiline_scrollback(void) {
    TEST("scroll_up_multiline_scrollback");
    screen_buffer_t *screen = screen_buffer_create(3, 10, 10);
    if (!screen) { FAIL("Failed to create screen buffer"); }
    vt100_parser_t parser;
    vt100_parser_init(&parser);

    feed_text(screen, &parser, "A\r\nB\r\nC");
    feed_text(screen, &parser, "\x1b[2S");

    if (screen->scrollback_used != 2 ||
        !scrollback_line_starts(screen, 0, "A") ||
        !scrollback_line_starts(screen, 1, "B")) {
        screen_buffer_destroy(screen);
        FAIL("CSI 2 S did not save both scrolled lines");
    }
    if (!screen_buffer_get_cell(screen, 0, 0) || screen_buffer_get_cell(screen, 0, 0)->ch != 'C') {
        screen_buffer_destroy(screen);
        FAIL("Screen content wrong after CSI 2 S");
    }
    screen_buffer_destroy(screen);
    PASS();
}

/* Narrowing the screen must not leave half of a double-width character */
void test_resize_wide_boundary(void) {
    TEST("resize_wide_boundary");
    screen_buffer_t *screen = screen_buffer_create(2, 6, 0);
    if (!screen) { FAIL("Failed to create screen buffer"); }
    vt100_parser_t parser;
    vt100_parser_init(&parser);

    /* col0 A, col1 B, col2/3 wide U+4E2D, col4 C */
    feed_text(screen, &parser, "AB\xe4\xb8\xad" "C");
    if (screen->cells[2].ch != 0x4E2D || screen->cells[3].ch != CELL_CONTINUATION) {
        screen_buffer_destroy(screen);
        FAIL("setup did not place wide char as expected");
    }
    if (screen_buffer_resize(screen, 2, 3) != 0) {
        screen_buffer_destroy(screen);
        FAIL("Resize failed");
    }
    if (screen->cells[0].ch != 'A' || screen->cells[1].ch != 'B' ||
        screen->cells[2].ch != ' ') {
        screen_buffer_destroy(screen);
        FAIL("Cut wide character left an orphaned lead cell");
    }
    screen_buffer_destroy(screen);
    PASS();
}

/* ---- UTF-8 ---- */

/* Print `text` on a fresh screen and compare row 0 with `expect_line` */
static int utf8_row_is(int cols, const char *text, int row, const char *expect_line) {
    screen_buffer_t *screen = screen_buffer_create(4, cols, 10);
    if (!screen) return 0;
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, text);
    char line[256];
    screen_buffer_get_line(screen, row, line, sizeof(line));
    /* Trailing blanks are not interesting */
    size_t n = strlen(line);
    while (n > 0 && line[n - 1] == ' ') line[--n] = '\0';
    int ok = strcmp(line, expect_line) == 0;
    if (!ok) printf("\n  got '%s' expected '%s'\n  ", line, expect_line);
    screen_buffer_destroy(screen);
    return ok;
}

void test_utf8_decode(void) {
    TEST("utf8_decode");
    
    if (!utf8_row_is(20, "\xe2\x95\xad\xe2\x94\x80\xe2\x94\x80\xe2\x95\xae", 0,
                     "\xe2\x95\xad\xe2\x94\x80\xe2\x94\x80\xe2\x95\xae")) {
        FAIL("box drawing characters not preserved");
    }
    if (!utf8_row_is(20, "caf\xc3\xa9 \xe2\x9c\x93 \xf0\x9f\x98\x80x", 0,
                     "caf\xc3\xa9 \xe2\x9c\x93 \xf0\x9f\x98\x80x")) {
        FAIL("2, 3 and 4 byte characters not preserved");
    }
    PASS();
}

void test_utf8_cursor_and_width(void) {
    TEST("utf8_cursor_and_width");
    
    screen_buffer_t *screen = screen_buffer_create(4, 20, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    
    /* Three 3-byte characters are 3 columns, not 9 */
    feed_text(screen, &parser, "\xe2\x94\x82\xe2\x94\x80\xe2\x94\x82");
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    if (col != 3) {
        screen_buffer_destroy(screen);
        FAIL("cursor advanced per byte instead of per character");
    }
    
    /* Wide characters take two columns */
    feed_text(screen, &parser, "\xe6\x97\xa5\xe6\x9c\xac");
    screen_buffer_get_cursor(screen, &row, &col);
    if (col != 7) {
        screen_buffer_destroy(screen);
        FAIL("wide characters should advance two columns");
    }
    screen_buffer_destroy(screen);
    
    /* Combining mark has no width and stays with its base: "e" + U+0301 */
    if (!utf8_row_is(10, "e\xcc\x81x", 0, "e\xcc\x81x")) {
        FAIL("combining character should be kept on its base");
    }
    
    /* Wide character that does not fit in the last column wraps */
    if (!utf8_row_is(5, "abcd\xe6\x97\xa5", 0, "abcd") ||
        !utf8_row_is(5, "abcd\xe6\x97\xa5", 1, "\xe6\x97\xa5")) {
        FAIL("wide character at the last column should wrap");
    }
    PASS();
}

void test_utf8_wide_overwrite(void) {
    TEST("utf8_wide_overwrite");
    
    /* Overwrite the right half of a wide character: "日本" then BS, 'x' */
    if (!utf8_row_is(10, "\xe6\x97\xa5\xe6\x9c\xac\x1b[1Dx", 0, "\xe6\x97\xa5 x")) {
        FAIL("overwriting the right half should blank the left half");
    }
    /* Overwrite the left half: CR, 'x' */
    if (!utf8_row_is(10, "\xe6\x97\xa5\xe6\x9c\xac\rx", 0, "x \xe6\x9c\xac")) {
        FAIL("overwriting the left half should blank the right half");
    }
    /* Erase from the middle of a wide character */
    if (!utf8_row_is(10, "a\xe6\x97\xa5" "b\x1b[1;3H\x1b[K", 0, "a")) {
        FAIL("erase starting inside a wide character should remove it");
    }
    PASS();
}

void test_utf8_invalid(void) {
    TEST("utf8_invalid");
    
    /* Stray continuation byte, 0xFF */
    if (!utf8_row_is(10, "a\x80" "b\xff" "c", 0, "a\xef\xbf\xbd" "b\xef\xbf\xbd" "c")) {
        FAIL("stray bytes should print U+FFFD");
    }
    /* Truncated sequence followed by ASCII: the ASCII byte must survive */
    if (!utf8_row_is(10, "\xe2\x94" "A", 0, "\xef\xbf\xbd" "A")) {
        FAIL("truncated sequence should print U+FFFD then continue");
    }
    /* Overlong encoding of NUL and of '/' */
    if (!utf8_row_is(10, "\xc0\x80\xe0\x80\xaf", 0, "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd")) {
        FAIL("overlong encodings should be rejected");
    }
    /* UTF-16 surrogate U+D800 (ED A0 80) */
    if (!utf8_row_is(10, "\xed\xa0\x80" "z", 0, "\xef\xbf\xbd" "z")) {
        FAIL("surrogates should be rejected");
    }
    /* Escape sequence interrupts a partial character */
    if (!utf8_row_is(10, "\xe2\x94\x1b[1;4Hq", 0, "\xef\xbf\xbd  q")) {
        FAIL("escape sequence should end a partial character");
    }
    PASS();
}

void test_utf8_output_bounds(void) {
    TEST("utf8_output_bounds");
    
    screen_buffer_t *screen = screen_buffer_create(2, 10, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "\xc3\xa9\xc3\xa9\xc3\xa9");
    
    /* 5 bytes hold two 2-byte characters + NUL; never half of one */
    char small[5];
    memset(small, 'Z', sizeof(small));
    size_t n = screen_buffer_get_line(screen, 0, small, sizeof(small));
    if (n != 4 || strcmp(small, "\xc3\xa9\xc3\xa9") != 0) {
        screen_buffer_destroy(screen);
        FAIL("line should be cut on a character boundary");
    }
    
    char text[4];
    n = screen_buffer_get_text(screen, text, sizeof(text));
    if (n != 3 || strcmp(text, "\xc3\xa9\n") != 0) {
        screen_buffer_destroy(screen);
        FAIL("text should be cut on a character boundary");
    }
    screen_buffer_destroy(screen);
    PASS();
}

void test_utf8_scrollback(void) {
    TEST("utf8_scrollback");
    
    screen_buffer_t *screen = screen_buffer_create(2, 6, 5);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "\xe2\x94\x82hi\xe6\x97\xa5\r\nline2\r\nline3\r\n");
    
    const char_cell_t *cells = screen_buffer_get_scrollback_line(screen, 0);
    if (!cells) {
        screen_buffer_destroy(screen);
        FAIL("no scrollback line");
    }
    char line[64];
    screen_buffer_cells_to_utf8(screen, cells, screen->cols, line, sizeof(line));
    size_t len = strlen(line);
    while (len > 0 && line[len - 1] == ' ') line[--len] = '\0';
    if (strcmp(line, "\xe2\x94\x82hi\xe6\x97\xa5") != 0) {
        screen_buffer_destroy(screen);
        FAIL("scrollback line not UTF-8");
    }
    screen_buffer_destroy(screen);
    PASS();
}


/* ---- Colours and attributes ---- */

void test_sgr_colors(void) {
    TEST("sgr_colors");
    
    screen_buffer_t *screen = screen_buffer_create(2, 20, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser,
              "\x1b[31mA\x1b[92mB\x1b[38;5;200mC\x1b[38;2;10;20;30mD"
              "\x1b[44;1mE\x1b[0mF");
    
    const char_cell_t *c = screen->cells;
    if (c[0].attr.fg_color != COLOR_PALETTE(1)) { screen_buffer_destroy(screen); FAIL("31 = palette 1"); }
    if (c[1].attr.fg_color != COLOR_PALETTE(10)) { screen_buffer_destroy(screen); FAIL("92 = bright green (palette 10)"); }
    if (c[2].attr.fg_color != COLOR_PALETTE(200)) { screen_buffer_destroy(screen); FAIL("38;5;200"); }
    if (c[3].attr.fg_color != COLOR_RGB(10, 20, 30)) { screen_buffer_destroy(screen); FAIL("38;2;10;20;30"); }
    if (c[4].attr.bg_color != COLOR_PALETTE(4) || !c[4].attr.bold ||
        c[4].attr.fg_color != COLOR_RGB(10, 20, 30)) {
        screen_buffer_destroy(screen);
        FAIL("44;1 keeps fg, sets bg and bold");
    }
    if (c[5].attr.fg_color != COLOR_DEFAULT || c[5].attr.bg_color != COLOR_DEFAULT || c[5].attr.bold) {
        screen_buffer_destroy(screen);
        FAIL("reset");
    }
    screen_buffer_destroy(screen);
    PASS();
}

void test_sgr_truecolor_does_not_leak_params(void) {
    TEST("sgr_truecolor_does_not_leak_params");
    
    /* r;g;b of a truecolour must not be taken as SGR codes (1 = bold, 4 = underline, 7 = reverse) */
    screen_buffer_t *screen = screen_buffer_create(1, 10, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "\x1b[38;2;1;4;7mX\x1b[48;2;300;0;0mY\x1b[38;5mZ");
    
    const char_cell_t *c = screen->cells;
    if (c[0].attr.fg_color != COLOR_RGB(1, 4, 7) || c[0].attr.bold || c[0].attr.underline || c[0].attr.reverse) {
        screen_buffer_destroy(screen);
        FAIL("truecolour params leaked into other attributes");
    }
    if (c[1].attr.bg_color != COLOR_DEFAULT) { screen_buffer_destroy(screen); FAIL("out of range rgb ignored"); }
    if (c[2].attr.fg_color != COLOR_RGB(1, 4, 7)) { screen_buffer_destroy(screen); FAIL("truncated 38;5 ignored"); }
    screen_buffer_destroy(screen);
    PASS();
}

void test_sgr_colon_form(void) {
    TEST("sgr_colon_form");
    
    screen_buffer_t *screen = screen_buffer_create(1, 20, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    /* A: 38:2::r:g:b + 48:2:r:g:b (no colour space), B: 38:5:n, C: 4:3 curly underline,
     * D: 4:0 underline off, E: colon form mixed with ';' form, F: unknown colon SGR ignored,
     * G: colon in a non-SGR sequence is dropped */
    feed_text(screen, &parser, "\x1b[38:2::10:20:30;48:2:1:2:3mA\x1b[38:5:200mB\x1b[4:3mC\x1b[4:0mD"
                               "\x1b[0;1;38;2;4;5;6mE\x1b[1:5mF\x1b[2:3AG");
    const char_cell_t *c = screen->cells;
    if (c[0].attr.fg_color != COLOR_RGB(10, 20, 30)) { screen_buffer_destroy(screen); FAIL("38:2::r:g:b"); }
    if (c[0].attr.bg_color != COLOR_RGB(1, 2, 3)) { screen_buffer_destroy(screen); FAIL("48:2:r:g:b"); }
    if (c[0].attr.bold || c[0].attr.underline || c[0].attr.italic || c[0].attr.dim) {
        screen_buffer_destroy(screen); FAIL("colour parameters leaked into attributes");
    }
    if (c[1].attr.fg_color != COLOR_PALETTE(200)) { screen_buffer_destroy(screen); FAIL("38:5:n"); }
    if (!c[2].attr.underline || c[2].attr.italic) { screen_buffer_destroy(screen); FAIL("4:3"); }
    if (c[3].attr.underline) { screen_buffer_destroy(screen); FAIL("4:0"); }
    if (c[4].attr.fg_color != COLOR_RGB(4, 5, 6) || !c[4].attr.bold) { screen_buffer_destroy(screen); FAIL("semicolon form"); }
    if (c[5].attr.blink) { screen_buffer_destroy(screen); FAIL("1:5 sub-parameter taken as blink"); }
    if (c[6].attr.fg_color != c[5].attr.fg_color || screen->cursor.row != 0) { screen_buffer_destroy(screen); FAIL("non-SGR colon"); }
    screen_buffer_destroy(screen);
    PASS();
}

void test_attr_to_sgr(void) {
    TEST("attr_to_sgr");
    
    char_attr_t a;
    memset(&a, 0, sizeof(a));
    char buf[96];
    screen_buffer_attr_to_sgr(&a, buf, sizeof(buf));
    if (strcmp(buf, "\x1b[0m") != 0) { FAIL("default attributes"); }
    
    a.bold = 1;
    a.underline = 1;
    a.fg_color = COLOR_PALETTE(2);
    a.bg_color = COLOR_PALETTE(12);
    screen_buffer_attr_to_sgr(&a, buf, sizeof(buf));
    if (strcmp(buf, "\x1b[0;1;4;32;104m") != 0) { FAIL(buf); }
    
    a.fg_color = COLOR_PALETTE(200);
    a.bg_color = COLOR_RGB(1, 2, 3);
    screen_buffer_attr_to_sgr(&a, buf, sizeof(buf));
    if (strcmp(buf, "\x1b[0;1;4;38;5;200;48;2;1;2;3m") != 0) { FAIL(buf); }
    
    if (screen_buffer_attr_to_sgr(&a, buf, 5) != 0) { FAIL("too small buffer must return 0"); }
    PASS();
}

void test_render_ansi(void) {
    TEST("render_ansi");
    
    screen_buffer_t *screen = screen_buffer_create(3, 10, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "plain \x1b[1;31mred\x1b[0m\r\n\x1b[44m  \x1b[0m\r\n");
    
    size_t len = 0;
    char *out = screen_buffer_render_ansi(screen, &len);
    if (!out) { screen_buffer_destroy(screen); FAIL("render failed"); }
    const char *expect = "plain \x1b[0;1;31mred\x1b[0m\r\n\x1b[0;44m  \x1b[0m\r\n";
    int ok = len == strlen(out) && strcmp(out, expect) == 0;
    if (!ok) printf("\n  got: %s\n", out);
    free(out);
    screen_buffer_destroy(screen);
    if (!ok) { FAIL("unexpected render output"); }
    PASS();
}


/* ---- Combining characters ---- */

void test_combining_marks(void) {
    TEST("combining_marks");
    
    /* Decomposed accent, two marks on one base, cursor does not move for marks */
    screen_buffer_t *screen = screen_buffer_create(2, 20, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "e\xcc\x81" "a\xcc\x88\xcc\xa3" "z");
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    if (col != 3) { screen_buffer_destroy(screen); FAIL("marks must not advance the cursor"); }
    
    char line[64];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    line[strcspn(line, " ")] = '\0';
    if (strcmp(line, "e\xcc\x81" "a\xcc\x88\xcc\xa3" "z") != 0) {
        screen_buffer_destroy(screen);
        FAIL("marks lost in line text");
    }
    
    /* A mark after the cursor moved is not attached to the old character */
    screen_buffer_destroy(screen);
    if (!utf8_row_is(10, "ab\x1b[3G\xcc\x81x", 0, "abx")) {
        FAIL("mark after cursor movement must be dropped");
    }
    
    /* Overwriting a character with marks replaces it completely */
    if (!utf8_row_is(10, "e\xcc\x81\rX", 0, "X")) {
        FAIL("overwrite should drop the marks");
    }
    PASS();
}

void test_combining_sequences(void) {
    TEST("combining_sequences");
    
    /* Skin tone modifier stays with the emoji: thumbs up + U+1F3FD */
    if (!utf8_row_is(10, "\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbdx", 0,
                     "\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbdx")) {
        FAIL("skin tone modifier should attach to the emoji");
    }
    
    /* ZWJ sequence: man ZWJ woman is one character, 2 columns */
    screen_buffer_t *screen = screen_buffer_create(2, 20, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9y");
    int row, col;
    screen_buffer_get_cursor(screen, &row, &col);
    char line[64];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    line[strcspn(line, " ")] = '\0';
    int ok = col == 3 && strcmp(line, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9y") == 0;
    screen_buffer_destroy(screen);
    if (!ok) { FAIL("ZWJ sequence should be a single 2-column cell"); }
    PASS();
}

void test_combining_wrap_and_copy(void) {
    TEST("combining_wrap_and_copy");
    
    /* Mark after a character in the last column (the cursor already wrapped) */
    screen_buffer_t *screen = screen_buffer_create(3, 4, 5);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "abce\xcc\x81" "x");
    char line[64];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    if (strcmp(line, "abce\xcc\x81") != 0) { screen_buffer_destroy(screen); FAIL("mark at last column"); }
    
    /* Marks survive scrolling into the scrollback and a resize */
    feed_text(screen, &parser, "\r\n\r\n\r\n");
    const char_cell_t *cells = screen_buffer_get_scrollback_line(screen, 0);
    if (!cells) { screen_buffer_destroy(screen); FAIL("no scrollback"); }
    screen_buffer_cells_to_utf8(screen, cells, screen->cols, line, sizeof(line));
    if (strcmp(line, "abce\xcc\x81") != 0) { screen_buffer_destroy(screen); FAIL("marks lost in scrollback"); }
    screen_buffer_resize(screen, 3, 8);
    cells = screen_buffer_get_scrollback_line(screen, 0);
    screen_buffer_cells_to_utf8(screen, cells, 4, line, sizeof(line));
    if (strcmp(line, "abce\xcc\x81") != 0) { screen_buffer_destroy(screen); FAIL("marks lost after resize"); }
    
    /* The text size matches what get_text writes */
    char *text = malloc(screen_buffer_text_size(screen));
    size_t n = screen_buffer_get_text(screen, text, screen_buffer_text_size(screen));
    int sized = n + 1 <= screen_buffer_text_size(screen);
    free(text);
    screen_buffer_destroy(screen);
    if (!sized) { FAIL("text size too small"); }
    PASS();
}

void test_grapheme_widths(void) {
    TEST("grapheme_widths");
    
    screen_buffer_t *screen = screen_buffer_create(3, 10, 0);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    uint32_t cps[CLUSTER_MAX_CPS];
    const char_cell_t *c;
    
    /* U+2764 + FE0F takes 2 columns, plain U+2764 and 'a' + FE0F stay narrow */
    feed_text(screen, &parser, "a\xe2\x9d\xa4\xef\xb8\x8f" "b" "\xe2\x9d\xa4" "c" "a\xef\xb8\x8f" "d");
    c = screen->cells;
    if (c[2].ch != CELL_CONTINUATION || c[3].ch != 'b') { screen_buffer_destroy(screen); FAIL("FE0F did not widen the heart"); }
    if (screen_buffer_cell_codepoints(screen, &c[1], cps) != 2 || cps[1] != 0xFE0F) { screen_buffer_destroy(screen); FAIL("heart cluster"); }
    if (c[5].ch != 'c') { screen_buffer_destroy(screen); FAIL("text-presentation heart widened"); }
    if (screen_buffer_cell_codepoints(screen, &c[6], cps) != 2 || c[7].ch != 'd') { screen_buffer_destroy(screen); FAIL("FE0F after a letter"); }
    
    /* A flag (two regional indicators) takes 2 columns, an odd one starts a new flag */
    feed_text(screen, &parser, "\r\n\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa" "x\xf0\x9f\x87\xab\xf0\x9f\x87\xb7\xf0\x9f\x87\xa9y");
    c = screen->cells + 10;
    if (screen_buffer_cell_codepoints(screen, &c[0], cps) != 2 || c[1].ch != CELL_CONTINUATION || c[2].ch != 'x') {
        screen_buffer_destroy(screen); FAIL("flag is not one 2-column cell");
    }
    if (screen_buffer_cell_codepoints(screen, &c[3], cps) != 2 || screen_buffer_cell_codepoints(screen, &c[5], cps) != 1 || c[7].ch != 'y') {
        screen_buffer_destroy(screen); FAIL("flag pairing");
    }
    
    /* Hangul conjoining jamo L + V + T form one 2-column syllable */
    feed_text(screen, &parser, "\r\n\xe1\x84\x92\xe1\x85\xa1\xe1\x86\xab" "z");
    c = screen->cells + 20;
    if (screen_buffer_cell_codepoints(screen, &c[0], cps) != 3 || c[1].ch != CELL_CONTINUATION || c[2].ch != 'z') {
        screen_buffer_destroy(screen); FAIL("jamo syllable");
    }
    screen_buffer_destroy(screen);
    
    /* FE0F in the last column: the heart moves to the next line (a wide character that does not fit) */
    screen = screen_buffer_create(2, 4, 0);
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "abc\xe2\x9d\xa4\xef\xb8\x8f" "d");
    c = screen->cells;
    if (c[3].ch != ' ' || screen_buffer_cell_codepoints(screen, &c[4], cps) != 2 ||
        c[5].ch != CELL_CONTINUATION || c[6].ch != 'd') {
        screen_buffer_destroy(screen); FAIL("FE0F in the last column");
    }
    screen_buffer_destroy(screen);
    
    /* ... at the bottom of the screen the line scrolls; with auto wrap off nothing moves */
    screen = screen_buffer_create(2, 4, 0);
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "ab\r\ncde\xe2\x9d\xa4\xef\xb8\x8f" "f");
    c = screen->cells;
    if (c[0].ch != 'c' || c[3].ch != ' ' || screen_buffer_cell_codepoints(screen, &c[4], cps) != 2 || c[6].ch != 'f') {
        screen_buffer_destroy(screen); FAIL("FE0F in the last column of the last row");
    }
    screen_buffer_destroy(screen);
    screen = screen_buffer_create(2, 4, 0);
    vt100_parser_init(&parser);
    screen->auto_wrap = false;
    feed_text(screen, &parser, "abc\xe2\x9d\xa4\xef\xb8\x8f" "d");
    if (screen->cells[3].ch != 'd' || screen->cells[4].ch != ' ') { screen_buffer_destroy(screen); FAIL("FE0F with auto wrap off"); }
    screen_buffer_destroy(screen);
    
    /* Keycap 1 FE0F U+20E3 takes 2 columns, without FE0F it stays narrow; tag sequences stay one cell */
    screen = screen_buffer_create(3, 12, 0);
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "1\xef\xb8\x8f\xe2\x83\xa3" "z" "2\xe2\x83\xa3" "y");
    c = screen->cells;
    if (screen_buffer_cell_codepoints(screen, &c[0], cps) != 3 || c[1].ch != CELL_CONTINUATION || c[2].ch != 'z') {
        screen_buffer_destroy(screen); FAIL("keycap");
    }
    if (c[3].ch == CELL_CONTINUATION || c[4].ch != 'y') { screen_buffer_destroy(screen); FAIL("keycap without FE0F stays narrow"); }
    feed_text(screen, &parser, "\r\n\xf0\x9f\x8f\xb4\xf3\xa0\x81\xa7\xf3\xa0\x81\xa2\xf3\xa0\x81\xa5\xf3\xa0\x81\xae"
                               "\xf3\xa0\x81\xa7\xf3\xa0\x81\xbf" "x");
    c = screen->cells + 12;
    if (screen_buffer_cell_codepoints(screen, &c[0], cps) != 7 || c[1].ch != CELL_CONTINUATION || c[2].ch != 'x') {
        screen_buffer_destroy(screen); FAIL("tag sequence");
    }
    screen_buffer_destroy(screen);
    PASS();
}

void test_cluster_pool_limits(void) {
    TEST("cluster_pool_limits");
    
    /* More distinct clusters than the pool holds: the base characters stay, extra marks are dropped */
    screen_buffer_t *screen = screen_buffer_create(1, 200, 0);
    for (uint32_t i = 0; i < CLUSTER_POOL_MAX + 50; i++) {
        screen_buffer_set_cursor(screen, 0, 0);
        screen->last_row = -1;
        screen_buffer_put_codepoint(screen, 'a' + (i % 20));
        screen_buffer_put_codepoint(screen, 0x0300 + (i % 100));
        screen_buffer_put_codepoint(screen, 0x0300 + ((i / 100) % 100));
        screen_buffer_put_codepoint(screen, 0x0300 + ((i / 10000) % 100) + 1);
    }
    if (screen->cluster_count > CLUSTER_POOL_MAX) { screen_buffer_destroy(screen); FAIL("pool grew beyond the limit"); }
    
    screen_buffer_destroy(screen);
    
    /* A long run of marks is cut at CLUSTER_MAX_CPS code points */
    screen = screen_buffer_create(1, 200, 0);
    screen_buffer_set_cursor(screen, 0, 10);
    screen->last_row = -1;
    screen_buffer_put_codepoint(screen, 'q');
    for (int i = 0; i < 20; i++) screen_buffer_put_codepoint(screen, 0x0300 + i);
    uint32_t cps[CLUSTER_MAX_CPS];
    int n = screen_buffer_cell_codepoints(screen, screen_buffer_get_cell(screen, 0, 10), cps);
    screen_buffer_destroy(screen);
    if (n != CLUSTER_MAX_CPS) { FAIL("cluster not capped"); }
    PASS();
}

void test_huge_csi_parameters(void) {
    TEST("huge_csi_parameters");
    
    /* Huge counts must neither overflow cursor arithmetic nor loop for ages */
    screen_buffer_t *screen = screen_buffer_create(5, 10, 5);
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    feed_text(screen, &parser, "abc\x1b[2147483647B\x1b[2147483647C\x1b[2147483647A\x1b[2147483647D");
    feed_text(screen, &parser, "\x1b[2000000000S\x1b[2000000000T\x1b[999999999999999999A");
    feed_text(screen, &parser, "\x1b[2147483647;2147483647H\x1b[2147483647L\x1b[2147483647M");
    if (screen->cursor.row < 0 || screen->cursor.row >= 5 ||
        screen->cursor.col < 0 || screen->cursor.col >= 10) {
        screen_buffer_destroy(screen);
        FAIL("cursor out of range");
    }
    screen_buffer_destroy(screen);
    PASS();
}


/* Private modes and the alternate screen */
void test_private_modes(void) {
    TEST("private_modes_and_alt_screen");
    
    vt100_parser_t parser;
    vt100_parser_init(&parser);
    screen_buffer_t *screen = screen_buffer_create(4, 10, 20);
    char buf[256];
    
    /* Defaults emit nothing */
    assert(screen_buffer_modes_to_ansi(screen, buf, sizeof(buf)) == 0);
    
    feed_text(screen, &parser, "\x1b[?25l\x1b[?1h\x1b[?1000;1006h\x1b[?2004h\x1b[?1004h\x1b[?7l");
    assert(!screen->cursor.visible && screen->app_cursor_keys && !screen->auto_wrap);
    assert(screen->mouse_track == 1000 && screen->mouse_encoding == 1006);
    assert(screen->bracketed_paste && screen->focus_events);
    size_t n = screen_buffer_modes_to_ansi(screen, buf, sizeof(buf));
    assert(n > 0 && strstr(buf, "\x1b[?25l") && strstr(buf, "\x1b[?1h") && strstr(buf, "\x1b[?7l"));
    assert(strstr(buf, "\x1b[?1000h") && strstr(buf, "\x1b[?1006h"));
    assert(strstr(buf, "\x1b[?2004h") && strstr(buf, "\x1b[?1004h"));
    
    /* Reset of another tracking mode keeps the active one */
    feed_text(screen, &parser, "\x1b[?1002l");
    assert(screen->mouse_track == 1000);
    feed_text(screen, &parser, "\x1b[?1000l\x1b[?1006l\x1b[?25h\x1b[?1l\x1b[?2004l\x1b[?1004l\x1b[?7h");
    assert(screen_buffer_modes_to_ansi(screen, buf, sizeof(buf)) == 0);
    
    /* Plain (non ?) set/reset mode is ignored */
    feed_text(screen, &parser, "\x1b[25l");
    assert(screen->cursor.visible);
    
    /* Alternate screen 1049: main content comes back, cursor restored */
    feed_text(screen, &parser, "main\r\nline2\x1b[3;4H");
    for (int i = 0; i < 8; i++) feed_text(screen, &parser, "\r\nx");   /* scroll some lines */
    int used_before = screen->scrollback_used;
    assert(used_before > 0);
    feed_text(screen, &parser, "\x1b[2;3H\x1b[?1049h");
    assert(screen->in_alt);
    char line[64];
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    assert(line[0] == ' ');                       /* alternate screen starts blank */
    feed_text(screen, &parser, "ALT\r\n\r\n\r\n\r\n\r\nmore");
    assert(screen->scrollback_used == used_before);   /* no scrollback in alt */
    size_t main_len = 0;
    char *main_ansi = screen_buffer_render_main_ansi(screen, &main_len);
    assert(main_ansi != NULL && main_len > 0);
    free(main_ansi);
    feed_text(screen, &parser, "\x1b[?1049l");
    assert(!screen->in_alt);
    assert(screen->cursor.row == 1 && screen->cursor.col == 2);   /* restored */
    assert(screen_buffer_render_main_ansi(screen, &main_len) == NULL);
    
    /* 1047 clears the alternate screen when leaving; 47 does not */
    feed_text(screen, &parser, "\x1b[?47h");
    feed_text(screen, &parser, "\x1b[HKEEP\x1b[?47l\x1b[?47h");
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    assert(strncmp(line, "KEEP", 4) == 0);
    feed_text(screen, &parser, "\x1b[?47l\x1b[?1047h\x1b[HGONE\x1b[?1047l\x1b[?1047h");
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    assert(line[0] == ' ');
    feed_text(screen, &parser, "\x1b[?1047l");
    
    /* Resize while the alternate screen is up keeps both grids consistent */
    feed_text(screen, &parser, "\x1b[?1049h");
    assert(screen_buffer_resize(screen, 6, 20) == 0);
    assert(screen->in_alt && screen->other_cells);
    feed_text(screen, &parser, "\x1b[6;20Hz\x1b[?1049l");
    assert(!screen->in_alt);
    screen_buffer_get_line(screen, 0, line, sizeof(line));
    assert(line[0] != '\0');
    
    screen_buffer_destroy(screen);
    PASS();
}

int main(void) {
    printf("=== Terminal Emulation Tests ===\n\n");
    
    /* VT100 Parser Tests */
    test_vt100_parser_init();
    test_vt100_parse_printable();
    test_vt100_parse_cursor_up();
    test_vt100_default_parameters();
    test_vt100_parse_sgr();
    
    /* Screen Buffer Tests */
    test_screen_buffer_create();
    test_screen_buffer_put_char();
    test_screen_buffer_cursor_movement();
    test_screen_buffer_erase();
    test_screen_buffer_process_sequence();
    test_screen_buffer_resize_scrollback();
    test_scroll_up_multiline_scrollback();
    test_resize_wide_boundary();
    /* UTF-8 */
    test_utf8_decode();
    test_utf8_cursor_and_width();
    test_utf8_wide_overwrite();
    test_utf8_invalid();
    test_utf8_output_bounds();
    test_utf8_scrollback();
    /* Colours */
    test_sgr_colors();
    test_sgr_truecolor_does_not_leak_params();
    test_sgr_colon_form();
    test_attr_to_sgr();
    test_render_ansi();
    /* Combining characters */
    test_combining_marks();
    test_combining_sequences();
    test_combining_wrap_and_copy();
    test_grapheme_widths();
    test_cluster_pool_limits();
    /* Private modes */
    test_private_modes();
    /* Robustness */
    test_huge_csi_parameters();
    

    
    printf("\n=== Results ===\n");
    printf("Passed: %d\n", tests_passed);
    printf("Failed: %d\n", tests_failed);
    
    return tests_failed > 0 ? 1 : 0;
}
