/* Regression tests for the shared containers and frontend contracts. */
#include "test_framework.h"
#include "util.h"
#include "lexer.h"
#include "parser.h"
#include "input.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

void test_vector_growth_and_overflow(void) {
    vector_t v = vector_init(sizeof(size_t));
    for (size_t i = 0; i < 1000; ++i) vector_push(&v, &i);
    for (size_t i = 0; i < v.count; ++i) ASSERT_EQ(((size_t *)v.data)[i], i);
    ASSERT_EQ(v.count, 1000);
    size_t *taken = vector_take(&v);
    ASSERT(v.data == nullptr);
    ASSERT_EQ(v.count, 0);
    ASSERT_EQ(taken[999], 999);
    free(taken);
    vector_destroy(&v, nullptr);
}

void test_string_growth(void) {
    vector_t text = vector_init(1);
    string_append(&text, "", 0);
    for (int i = 0; i < 10000; ++i) string_append(&text, "x", 1);
    ASSERT_EQ(strlen(text.data), 10000);
    ASSERT_EQ(strlen(text.data), 10000);
    vector_destroy(&text, nullptr);
}

void test_operator_storage_and_continuation(void) {
    bool error;
    token_array_t t = lexer_tokenize_all("a &\\\n& b |\\\n| c >\\\n> out", &error);
    ASSERT(!error);
    ASSERT_EQ(t.items[1].type, TOKEN_AND_IF);
    ASSERT_EQ(t.items[3].type, TOKEN_OR_IF);
    ASSERT_EQ(t.items[5].type, TOKEN_DGREATER);
    ASSERT_STR_EQ(token_text(&t.items[5]), ">>");
    ASSERT(t.items[1].text == nullptr);
    ASSERT(t.items[3].text == nullptr);
    ASSERT(t.items[5].text == nullptr);
    ASSERT_EQ(t.items[2].line, 2);
    token_array_free(&t);
}

void test_background_whole_and_or(void) {
    bool error;
    token_array_t t = lexer_tokenize_all("a && b & c", &error);
    ASSERT(!error);
    parser_t p = parser_init(t.items, t.count);
    ast_node_t *n = parser_parse(&p);
    ASSERT(n != nullptr);
    ASSERT_EQ(n->type, NODE_SEQUENCE);
    ASSERT_EQ(n->as.binary.left->type, NODE_BACKGROUND);
    ASSERT_EQ(n->as.binary.left->as.background.child->type, NODE_AND);
    token_array_free(&t);
    ASSERT_STR_EQ(n->as.binary.right->as.command.argv[0], "c");
    ast_node_free(n);
    parser_destroy(&p);
}

void test_parser_stream_and_incomplete(void) {
    token_t invalid[] = { {.type = TOKEN_EOF}, {.type = TOKEN_EOF} };
    parser_t p = parser_init(invalid, 2);
    ASSERT(parser_parse(&p) == nullptr);
    ASSERT(p.has_error);
    parser_destroy(&p);
    const char *inputs[] = {"a |", "(a", "(", "()", "a ; ;", "a >\n", "a &&\n"};
    bool incomplete[] = {true, true, true, false, false, false, true};
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); ++i) {
        bool error;
        token_array_t t = lexer_tokenize_all(inputs[i], &error);
        p = parser_init(t.items, t.count);
        ASSERT(parser_parse(&p) == nullptr);
        ASSERT(p.has_error);
        ASSERT_EQ(p.incomplete, incomplete[i]);
        parser_destroy(&p);
        token_array_free(&t);
    }
}

void test_input_reader(void) {
    int fds[2];
    ASSERT_EQ(pipe(fds), 0);
    ASSERT_EQ(write(fds[1], "a\nbc", 4), 4);
    ASSERT_EQ(close(fds[1]), 0);
    vector_t text = vector_init(1);
    ASSERT_EQ(input_read_line(fds[0], &text), 1);
    ASSERT_STR_EQ(text.data, "a\n");
    ASSERT_EQ(input_read_line(fds[0], &text), 1);
    ASSERT_STR_EQ(text.data, "a\nbc");
    ASSERT_EQ(input_read_line(fds[0], &text), 0);
    ASSERT_EQ(close(fds[0]), 0);
    vector_destroy(&text, nullptr);
    vector_destroy(&text, nullptr);
}
