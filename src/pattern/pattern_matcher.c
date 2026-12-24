#include "pshell/pattern_matcher.h"
#include "pshell/logger.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* GNU regex (glibc) reads \b, \<, \>, \s, \d and \w as extras. The BSD
 * engine behind macOS and the BSDs knows none of them, so expand the escapes
 * to bracketed classes there and keep one pattern meaning everywhere. */
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)

/* 1 when c is a word character, 0 when it is not, -1 when the pattern text
 * at that point is not a plain literal (class, group, escape). */
static int literal_wordness(const char *pattern, size_t i, size_t len) {
    if (i >= len) return 0;  /* pattern edge behaves as a non-word character */
    char c = pattern[i];
    if (c == ']' || c == '[' || c == '(' || c == ')' || c == '\\' ||
        c == '|' || c == '*' || c == '+' || c == '?' || c == '{' || c == '}' ||
        c == '^' || c == '$' || c == '.') {
        return -1;
    }
    return ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') || c == '_') ? 1 : 0;
}

/* Return a pattern with GNU escapes expanded, or NULL when the pattern holds
 * none the translation can decide on its own. */
static char *expand_word_boundaries(const char *pattern) {
    size_t len = strlen(pattern);
    char *out = malloc(len * 12 + 8);
    if (!out) return NULL;

    bool changed = false;
    bool in_bracket = false;
    size_t o = 0;

    for (size_t i = 0; i < len; i++) {
        char c = pattern[i];

        if (c == '\\' && i + 1 < len) {
            char esc = pattern[i + 1];
            const char *repl = NULL;

            if (!in_bracket) {
                if (esc == '<') {
                    repl = "[[:<:]]";
                } else if (esc == '>') {
                    repl = "[[:>:]]";
                } else if (esc == 's') {
                    repl = "[[:space:]]";
                } else if (esc == 'S') {
                    repl = "[^[:space:]]";
                } else if (esc == 'd') {
                    repl = "[0-9]";
                } else if (esc == 'D') {
                    repl = "[^0-9]";
                } else if (esc == 'w') {
                    repl = "[[:alnum:]_]";
                } else if (esc == 'W') {
                    repl = "[^[:alnum:]_]";
                } else if (esc == 'b') {
                    int prev = (o > 0) ? literal_wordness(out, o - 1, o) : 0;
                    int next = literal_wordness(pattern, i + 2, len);
                    if (prev == 0 && next == 1) {
                        repl = "[[:<:]]";      /* word start */
                    } else if (prev == 1 && next == 0) {
                        repl = "[[:>:]]";      /* word end */
                    }
                    /* Matching two word characters, or a neighbour whose
                     * literalness is unknown: leave \b as it is. */
                }
            }

            if (repl) {
                size_t rlen = strlen(repl);
                memcpy(out + o, repl, rlen);
                o += rlen;
                i++;
                changed = true;
                continue;
            }

            out[o++] = c;
            out[o++] = esc;
            i++;
            continue;
        }

        if (!in_bracket && c == '[') in_bracket = true;
        else if (in_bracket && c == ']') in_bracket = false;
        out[o++] = c;
    }

    out[o] = '\0';

    if (!changed) {
        free(out);
        return NULL;
    }
    return out;
}

#else

static char *expand_word_boundaries(const char *pattern) {
    (void)pattern;
    return NULL;
}

#endif

pattern_matcher_t *pattern_matcher_create(const char *pattern, bool case_sensitive) {
    if (!pattern) {
        log_error("Invalid pattern");
        return NULL;
    }
    
    pattern_matcher_t *matcher = calloc(1, sizeof(pattern_matcher_t));
    if (!matcher) {
        log_error("Failed to allocate pattern matcher");
        return NULL;
    }
    
    matcher->pattern = strdup(pattern);
    if (!matcher->pattern) {
        free(matcher);
        return NULL;
    }
    
    /* Set compilation flags */
    matcher->cflags = REG_EXTENDED;
    if (!case_sensitive) {
        matcher->cflags |= REG_ICASE;
    }
    
    /* Compile regex */
    char *expanded = expand_word_boundaries(pattern);
    int ret = regcomp(&matcher->regex, expanded ? expanded : pattern,
                      matcher->cflags);
    free(expanded);
    if (ret != 0) {
        char error_buf[256];
        regerror(ret, &matcher->regex, error_buf, sizeof(error_buf));
        log_error("Failed to compile regex '%s': %s", pattern, error_buf);
        free(matcher->pattern);
        free(matcher);
        return NULL;
    }
    
    matcher->compiled = true;
    
    log_debug("Created pattern matcher: pattern='%s', case_sensitive=%d", 
              pattern, case_sensitive);
    
    return matcher;
}

void pattern_matcher_destroy(pattern_matcher_t *matcher) {
    if (!matcher) return;
    
    if (matcher->compiled) {
        regfree(&matcher->regex);
    }
    
    free(matcher->pattern);
    free(matcher);
}

bool pattern_matcher_match(pattern_matcher_t *matcher, const char *text, match_result_t *result) {
    return pattern_matcher_match_offset(matcher, text, 0, result);
}

bool pattern_matcher_match_offset(pattern_matcher_t *matcher, const char *text,
                                  size_t offset, match_result_t *result) {
    if (!matcher || !text || !result) {
        return false;
    }
    
    if (!matcher->compiled) {
        log_error("Pattern not compiled");
        return false;
    }
    
    /* Initialize result */
    memset(result, 0, sizeof(*result));
    
    /* Allocate match array (1 for full match + up to 9 submatches) */
    const int max_matches = 10;
    regmatch_t *matches = calloc(max_matches, sizeof(regmatch_t));
    if (!matches) {
        log_error("Failed to allocate match array");
        return false;
    }
    
    /* Execute regex match */
    const char *search_text = text + offset;
    int ret = regexec(&matcher->regex, search_text, max_matches, matches, 0);
    
    if (ret == REG_NOMATCH) {
        free(matches);
        return false;
    }
    
    if (ret != 0) {
        char error_buf[256];
        regerror(ret, &matcher->regex, error_buf, sizeof(error_buf));
        log_error("Regex execution failed: %s", error_buf);
        free(matches);
        return false;
    }
    
    /* Match found */
    result->matched = true;
    result->start = offset + matches[0].rm_so;
    result->end = offset + matches[0].rm_eo;
    
    /* Extract matched text */
    size_t match_len = matches[0].rm_eo - matches[0].rm_so;
    result->matched_text = malloc(match_len + 1);
    if (result->matched_text) {
        memcpy(result->matched_text, search_text + matches[0].rm_so, match_len);
        result->matched_text[match_len] = '\0';
    }
    
    /* Count submatches */
    result->nmatch = 0;
    for (int i = 0; i < max_matches; i++) {
        if (matches[i].rm_so == -1) break;
        result->nmatch++;
    }
    
    /* Store match positions */
    result->matches = matches;
    
    log_debug("Pattern matched: start=%zu, end=%zu, text='%s'",
              result->start, result->end, result->matched_text ? result->matched_text : "");
    
    return true;
}

void match_result_free(match_result_t *result) {
    if (!result) return;
    
    free(result->matched_text);
    free(result->matches);
    
    memset(result, 0, sizeof(*result));
}

char *match_result_get_submatch(const char *text, const match_result_t *result, int index) {
    if (!text || !result || !result->matches) {
        return NULL;
    }
    
    if (index < 0 || index >= result->nmatch) {
        return NULL;
    }
    
    regmatch_t *match = &result->matches[index];
    if (match->rm_so == -1) {
        return NULL;
    }
    
    size_t len = match->rm_eo - match->rm_so;
    char *submatch = malloc(len + 1);
    if (!submatch) {
        return NULL;
    }
    
    memcpy(submatch, text + match->rm_so, len);
    submatch[len] = '\0';
    
    return submatch;
}

bool pattern_validate(const char *pattern, char *error_buf, size_t error_size) {
    if (!pattern) {
        if (error_buf && error_size > 0) {
            snprintf(error_buf, error_size, "Pattern is NULL");
        }
        return false;
    }
    
    regex_t regex;
    char *expanded = expand_word_boundaries(pattern);
    int ret = regcomp(&regex, expanded ? expanded : pattern, REG_EXTENDED);
    free(expanded);
    
    if (ret != 0) {
        if (error_buf && error_size > 0) {
            regerror(ret, &regex, error_buf, error_size);
        }
        return false;
    }
    
    regfree(&regex);
    return true;
}