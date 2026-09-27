#include "test_framework.h"

int g_tests_run = 0;
int g_tests_failed = 0;

// Lexer test declarations
void test_lexer_empty_and_whitespace(void);
void test_lexer_operators_and_maximal_munch(void);
void test_lexer_simple_words(void);
void test_lexer_single_quotes(void);
void test_lexer_double_quotes(void);
void test_lexer_word_concatenation(void);
void test_lexer_backslash_escaping(void);
void test_lexer_line_continuation(void);
void test_lexer_comments(void);
void test_lexer_unclosed_quotes(void);

int main(void) {
    TEST_SUITE_START("Lexer Tests");

    RUN_TEST(test_lexer_empty_and_whitespace);
    RUN_TEST(test_lexer_operators_and_maximal_munch);
    RUN_TEST(test_lexer_simple_words);
    RUN_TEST(test_lexer_single_quotes);
    RUN_TEST(test_lexer_double_quotes);
    RUN_TEST(test_lexer_word_concatenation);
    RUN_TEST(test_lexer_backslash_escaping);
    RUN_TEST(test_lexer_line_continuation);
    RUN_TEST(test_lexer_comments);
    RUN_TEST(test_lexer_unclosed_quotes);

    TEST_SUITE_END();

    return g_tests_failed == 0 ? 0 : 1;
}
