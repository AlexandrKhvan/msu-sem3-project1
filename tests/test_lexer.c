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
    token_array_t tokens = lexer_tokenize_all("| || & && ; ( ) < > >> & & > >", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 15);

    ASSERT_EQ(tokens.items[0].type, TOKEN_PIPE);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "|");

    ASSERT_EQ(tokens.items[1].type, TOKEN_OR_IF);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "||");

    ASSERT_EQ(tokens.items[2].type, TOKEN_AMPERSAND);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "&");

    ASSERT_EQ(tokens.items[3].type, TOKEN_AND_IF);
    ASSERT_STR_EQ(token_text(&tokens.items[3]), "&&");

    ASSERT_EQ(tokens.items[4].type, TOKEN_SEMICOLON);
    ASSERT_STR_EQ(token_text(&tokens.items[4]), ";");

    ASSERT_EQ(tokens.items[5].type, TOKEN_LPAREN);
    ASSERT_STR_EQ(token_text(&tokens.items[5]), "(");

    ASSERT_EQ(tokens.items[6].type, TOKEN_RPAREN);
    ASSERT_STR_EQ(token_text(&tokens.items[6]), ")");

    ASSERT_EQ(tokens.items[7].type, TOKEN_LESS);
    ASSERT_STR_EQ(token_text(&tokens.items[7]), "<");

    ASSERT_EQ(tokens.items[8].type, TOKEN_GREATER);
    ASSERT_STR_EQ(token_text(&tokens.items[8]), ">");

    ASSERT_EQ(tokens.items[9].type, TOKEN_DGREATER);
    ASSERT_STR_EQ(token_text(&tokens.items[9]), ">>");

    ASSERT_EQ(tokens.items[10].type, TOKEN_AMPERSAND);
    ASSERT_EQ(tokens.items[11].type, TOKEN_AMPERSAND);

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
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "ls");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "-la");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "/usr/local/bin");

    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[3]), "123");

    ASSERT_EQ(tokens.items[4].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_single_quotes(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("'hello world' '|&;<>' 'a\\b' ''", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 5);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "hello world");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "|&;<>");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "a\\b");

    // Empty single quotes produce zero-length word
    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[3]), "");

    ASSERT_EQ(tokens.items[4].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_double_quotes(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("\"hello world\" \"foo\\\"bar\" \"foo\\\\bar\" \"a\\tb\" \"\"", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 6);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "hello world");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "foo\"bar");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "foo\\bar");

    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[3]), "a\\tb");

    ASSERT_EQ(tokens.items[4].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[4]), "");

    ASSERT_EQ(tokens.items[5].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_word_concatenation(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("a\"b c\"d 'foo'\"bar\"baz prefix\"\"suffix", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "ab cd");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "foobarbaz");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "prefixsuffix");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_backslash_escaping(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("foo\\ bar foo\\|bar foo\\;bar", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "foo bar");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "foo|bar");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "foo;bar");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_line_continuation(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("echo \\\nhello foo\\\nbar", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "echo");
    ASSERT_EQ(tokens.items[0].line, 1);
    ASSERT_EQ(tokens.items[0].column, 1);

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "hello");
    ASSERT_EQ(tokens.items[1].line, 2);
    ASSERT_EQ(tokens.items[1].column, 1);

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "foobar");
    ASSERT_EQ(tokens.items[2].line, 2);
    ASSERT_EQ(tokens.items[2].column, 7);

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_comments(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("echo hi # this is comment\nfoo#bar \"#not_comment\"", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 6);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "echo");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "hi");

    ASSERT_EQ(tokens.items[2].type, TOKEN_NEWLINE);

    ASSERT_EQ(tokens.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[3]), "foo#bar");

    ASSERT_EQ(tokens.items[4].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[4]), "#not_comment");

    ASSERT_EQ(tokens.items[5].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_unclosed_quotes(void) {
    bool has_error = false;
    token_array_t tokens1 = lexer_tokenize_all("echo 'unclosed", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens1.count, 2);
    ASSERT_EQ(tokens1.items[0].type, TOKEN_WORD);
    ASSERT_EQ(tokens1.items[1].type, TOKEN_ERROR);
    ASSERT_EQ(tokens1.items[1].line, 1);
    ASSERT_EQ(tokens1.items[1].column, 6);
    ASSERT_STR_EQ(token_text(&tokens1.items[1]), "unexpected EOF while looking for matching SINGLE_QUOTE");
    token_array_free(&tokens1);

    has_error = false;
    token_array_t tokens2 = lexer_tokenize_all("echo \"unclosed", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens2.count, 2);
    ASSERT_EQ(tokens2.items[0].type, TOKEN_WORD);
    ASSERT_EQ(tokens2.items[1].type, TOKEN_ERROR);
    ASSERT_EQ(tokens2.items[1].line, 1);
    ASSERT_EQ(tokens2.items[1].column, 6);
    ASSERT_STR_EQ(token_text(&tokens2.items[1]), "unexpected EOF while looking for matching DOUBLE_QUOTE");
    token_array_free(&tokens2);
}

void test_lexer_trailing_backslash(void) {
    bool has_error = false;

    token_array_t tokens1 = lexer_tokenize_all("echo abc\\", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens1.count, 2);
    ASSERT_EQ(tokens1.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens1.items[0]), "echo");
    ASSERT_EQ(tokens1.items[1].type, TOKEN_ERROR);
    ASSERT_EQ(tokens1.items[1].line, 1);
    ASSERT_EQ(tokens1.items[1].column, 6);
    ASSERT_STR_EQ(token_text(&tokens1.items[1]), "unexpected EOF after backslash");
    token_array_free(&tokens1);

    has_error = false;
    token_array_t tokens2 = lexer_tokenize_all("\\", &has_error);
    ASSERT(has_error);
    ASSERT_EQ(tokens2.count, 1);
    ASSERT_EQ(tokens2.items[0].type, TOKEN_ERROR);
    ASSERT_EQ(tokens2.items[0].line, 1);
    ASSERT_EQ(tokens2.items[0].column, 1);
    ASSERT_STR_EQ(token_text(&tokens2.items[0]), "unexpected EOF after backslash");
    token_array_free(&tokens2);
}

void test_lexer_token_positions(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("ls -la\ncat | grep", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 7);

    ASSERT_EQ(tokens.items[0].line, 1);
    ASSERT_EQ(tokens.items[0].column, 1);

    ASSERT_EQ(tokens.items[1].line, 1);
    ASSERT_EQ(tokens.items[1].column, 4);

    ASSERT_EQ(tokens.items[2].line, 1);
    ASSERT_EQ(tokens.items[2].column, 7);

    ASSERT_EQ(tokens.items[3].line, 2);
    ASSERT_EQ(tokens.items[3].column, 1);

    ASSERT_EQ(tokens.items[4].line, 2);
    ASSERT_EQ(tokens.items[4].column, 5);

    ASSERT_EQ(tokens.items[5].line, 2);
    ASSERT_EQ(tokens.items[5].column, 7);

    ASSERT_EQ(tokens.items[6].type, TOKEN_EOF);

    token_array_free(&tokens);
}

void test_lexer_comment_edge_cases(void) {
    bool has_error = false;

    token_array_t tokens1 = lexer_tokenize_all("echo x;#comment", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(tokens1.count, 4);
    ASSERT_EQ(tokens1.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens1.items[0]), "echo");
    ASSERT_EQ(tokens1.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens1.items[1]), "x");
    ASSERT_EQ(tokens1.items[2].type, TOKEN_SEMICOLON);
    ASSERT_EQ(tokens1.items[3].type, TOKEN_EOF);
    token_array_free(&tokens1);

    has_error = false;
    token_array_t tokens2 = lexer_tokenize_all("\\#not_comment", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(tokens2.count, 2);
    ASSERT_EQ(tokens2.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens2.items[0]), "#not_comment");
    ASSERT_EQ(tokens2.items[1].type, TOKEN_EOF);
    token_array_free(&tokens2);
}

void test_lexer_multiline_quotes(void) {
    bool has_error = false;
    token_array_t tokens = lexer_tokenize_all("\"line1\nline2\"\nnext", &has_error);

    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);
    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "line1\nline2");
    ASSERT_EQ(tokens.items[0].line, 1);
    ASSERT_EQ(tokens.items[0].column, 1);

    ASSERT_EQ(tokens.items[1].type, TOKEN_NEWLINE);
    ASSERT_EQ(tokens.items[1].line, 2);
    ASSERT_EQ(tokens.items[1].column, 7);

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "next");
    ASSERT_EQ(tokens.items[2].line, 3);
    ASSERT_EQ(tokens.items[2].column, 1);

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);
    ASSERT_EQ(tokens.items[3].line, 3);
    ASSERT_EQ(tokens.items[3].column, 5);

    token_array_free(&tokens);
}

void test_lexer_step_by_step_api(void) {
    lexer_t l = lexer_init("echo hi");

    token_t t1 = lexer_next_token(&l);
    ASSERT_EQ(t1.type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&t1), "echo");
    token_free(&t1);

    token_t t2 = lexer_next_token(&l);
    ASSERT_EQ(t2.type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&t2), "hi");
    token_free(&t2);

    token_t t3 = lexer_next_token(&l);
    ASSERT_EQ(t3.type, TOKEN_EOF);
    token_free(&t3);

    lexer_destroy(&l);
}

void test_lexer_comments_after_operators(void) {
    bool has_error = false;
    token_array_t t1 = lexer_tokenize_all("a |#comment\nb", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(t1.count, 5);
    ASSERT_EQ(t1.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&t1.items[0]), "a");
    ASSERT_EQ(t1.items[1].type, TOKEN_PIPE);
    ASSERT_EQ(t1.items[2].type, TOKEN_NEWLINE);
    ASSERT_EQ(t1.items[3].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&t1.items[3]), "b");
    ASSERT_EQ(t1.items[4].type, TOKEN_EOF);
    token_array_free(&t1);

    token_array_t t2 = lexer_tokenize_all("cmd1 &&#comment1\ncmd2 ||#comment2\ncmd3", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(t2.count, 8);
    ASSERT_EQ(t2.items[0].type, TOKEN_WORD);
    ASSERT_EQ(t2.items[1].type, TOKEN_AND_IF);
    ASSERT_EQ(t2.items[2].type, TOKEN_NEWLINE);
    ASSERT_EQ(t2.items[3].type, TOKEN_WORD);
    ASSERT_EQ(t2.items[4].type, TOKEN_OR_IF);
    ASSERT_EQ(t2.items[5].type, TOKEN_NEWLINE);
    ASSERT_EQ(t2.items[6].type, TOKEN_WORD);
    ASSERT_EQ(t2.items[7].type, TOKEN_EOF);
    token_array_free(&t2);

    token_array_t t3 = lexer_tokenize_all("(>#c1\n<#c2\n)#c3", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(t3.count, 7);
    ASSERT_EQ(t3.items[0].type, TOKEN_LPAREN);
    ASSERT_EQ(t3.items[1].type, TOKEN_GREATER);
    ASSERT_EQ(t3.items[2].type, TOKEN_NEWLINE);
    ASSERT_EQ(t3.items[3].type, TOKEN_LESS);
    ASSERT_EQ(t3.items[4].type, TOKEN_NEWLINE);
    ASSERT_EQ(t3.items[5].type, TOKEN_RPAREN);
    ASSERT_EQ(t3.items[6].type, TOKEN_EOF);
    token_array_free(&t3);
}

void test_lexer_double_quote_special_escapes(void) {
    bool has_error = false;

    token_array_t tokens = lexer_tokenize_all("\"\\$VAR\" \"\\`cmd\\`\" \"\\a\"", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(tokens.count, 4);

    ASSERT_EQ(tokens.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[0]), "\\$VAR");

    ASSERT_EQ(tokens.items[1].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[1]), "\\`cmd\\`");

    ASSERT_EQ(tokens.items[2].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens.items[2]), "\\a");

    ASSERT_EQ(tokens.items[3].type, TOKEN_EOF);
    token_array_free(&tokens);

    has_error = false;
    token_array_t tokens2 = lexer_tokenize_all("\"escaped\\\"quote\\\\slash\\\nline\"", &has_error);
    ASSERT(!has_error);
    ASSERT_EQ(tokens2.count, 2);
    ASSERT_EQ(tokens2.items[0].type, TOKEN_WORD);
    ASSERT_STR_EQ(token_text(&tokens2.items[0]), "escaped\"quote\\slashline");
    ASSERT_EQ(tokens2.items[1].type, TOKEN_EOF);
    token_array_free(&tokens2);
}
