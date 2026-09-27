#include "test_framework.h"
#include "lexer.h"
#include <stdbool.h>
#include <string.h>

void test_lexer_empty_and_whitespace(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("   \t   ", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 1);
    ASSERT_EQ(tokens.items[0].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_operators_and_maximal_munch(void) {
    bool has_error = false;
    // Test both single and double-character operators
    token_array_t tokens = lexer_tokenize_all("| || & && ; ( ) < > >> & & > >", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 15);

    ASSERT_EQ(tokens.items[0].type, TOKEN_PIPE);
    ASSERT_STR_EQ(tokens.items[0].value, "|");

    ASSERT_EQ(tokens.items[1].type, TOKEN_OR_IF);
    ASSERT_STR_EQ(tokens.items[1].value, "||");

    ASSERT_EQ(tokens.items[2].type, TOKEN_AMPERSAND);
    ASSERT_STR_EQ(tokens.items[2].value, "&");

    ASSERT_EQ(tokens.items[3].type, TOKEN_AND_IF);
    ASSERT_STR_EQ(tokens.items[3].value, "&&");

    ASSERT_EQ(tokens.items[4].type, TOKEN_SEMICOLON);
    ASSERT_STR_EQ(tokens.items[4].value, ";");

    ASSERT_EQ(tokens.items[5].type, TOKEN_LPAREN);
    ASSERT_STR_EQ(tokens.items[5].value, "(");

    ASSERT_EQ(tokens.items[6].type, TOKEN_RPAREN);
    ASSERT_STR_EQ(tokens.items[6].value, ")");

    ASSERT_EQ(tokens.items[7].type, TOKEN_LESS);
    ASSERT_STR_EQ(tokens.items[7].value, "<");

    ASSERT_EQ(tokens.items[8].type, TOKEN_GREATER);
    ASSERT_STR_EQ(tokens.items[8].value, ">");

    ASSERT_EQ(tokens.items[9].type, TOKEN_DGREATER);
    ASSERT_STR_EQ(tokens.items[9].value, ">>");

    // & & should produce two TOKEN_AMPERSAND, not TOKEN_AND_IF
    ASSERT_EQ(tokens.items[10].type, TOKEN_AMPERSAND);
    ASSERT_EQ(tokens.items[11].type, TOKEN_AMPERSAND);

    // > > should produce two TOKEN_GREATER, not TOKEN_DGREATER
    ASSERT_EQ(tokens.items[12].type, TOKEN_GREATER);
    ASSERT_EQ(tokens.items[13].type, TOKEN_GREATER);

    ASSERT_EQ(tokens.items[14].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_simple_words(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("ls -la /usr/local/bin 123", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 5);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "ls");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "-la");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "/usr/local/bin");

    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[3].value, "123");

    ASSERT_EQ(tokens.items[4].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_single_quotes(void) {
    bool has_error = false;
    // All characters inside single quotes preserve their literal values
    token_array_t tokens = lexer_tokenize_all("'hello world' '|&;<>' 'a\\b' ''", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 5);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "hello world");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "|&;<>");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "a\\b");

    // Empty single quotes produce zero-length word
    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[3].value, "");

    ASSERT_EQ(tokens.items[4].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_double_quotes(void) {
    bool has_error = false;
    // Double quotes: backslash escapes \", \\, \n; retains literal value before any other char
    token_array_t tokens = lexer_tokenize_all("\"hello world\" \"foo\\\"bar\" \"foo\\\\bar\" \"a\\tb\" \"\"", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 6);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "hello world");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "foo\"bar");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "foo\\bar");

    // \t is not special in bash double quotes, \ stays literal
    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[3].value, "a\\tb");

    // Empty double quotes produce zero-length word
    ASSERT_EQ(tokens.items[4].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[4].value, "");

    ASSERT_EQ(tokens.items[5].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_word_concatenation(void) {
    bool has_error = false;
    // Quotes do not split words: a"b c"d -> ab cd
    token_array_t tokens = lexer_tokenize_all("a\"b c\"d 'foo'\"bar\"baz prefix\"\"suffix", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "ab cd");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "foobarbaz");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "prefixsuffix");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_backslash_escaping(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("foo\\ bar foo\\|bar foo\\;bar", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "foo bar");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "foo|bar");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "foo;bar");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_line_continuation(void) {
    bool has_error = false;
    // Line continuation with \<newline> inside and outside words
    token_array_t tokens = lexer_tokenize_all("echo \\\nhello foo\\\nbar", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "echo");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "hello");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[2].value, "foobar");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_comments(void) {
    bool has_error = false;
    // # at word beginning is comment; # inside a word is part of word
    token_array_t tokens = lexer_tokenize_all("echo hi # this is comment\nfoo#bar \"#not_comment\"", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 6);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[0].value, "echo");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[1].value, "hi");

    ASSERT_EQ(tokens.items[2].type, TOKEN_NEWLINE);

    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[3].value, "foo#bar");

    ASSERT_EQ(tokens.items[4].type, TOKEN_WORD);
    ASSERT_STR_EQ(tokens.items[4].value, "#not_comment");

    ASSERT_EQ(tokens.items[5].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_unclosed_quotes(void) {
    bool has_error = false;

    // Unclosed single quote
    token_array_t tokens1 = lexer_tokenize_all("echo 'unclosed", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens1.count, 2);
    ASSERT_EQ(tokens1.items[0].type, TOKEN_WORD);
    ASSERT_EQ(tokens1.items[1].type, TOKEN_ERROR);
    token_array_free(&tokens1);

    // Unclosed double quote
    has_error = false;
    token_array_t tokens2 = lexer_tokenize_all("echo \"unclosed", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens2.count, 2);
    ASSERT_EQ(tokens2.items[0].type, TOKEN_WORD);
    ASSERT_EQ(tokens2.items[1].type, TOKEN_ERROR);
    token_array_free(&tokens2);
}
