#include "test_framework.h"
#include "lexer.h"
#include "parser.h"
#include "ast.h"
#include <string.h>

static ast_node_t *parse_str(const char *input, parser_t *out_parser) {
    bool lex_err = false;
    token_array_t tokens = lexer_tokenize_all(input, &lex_err);
    *out_parser = parser_init(tokens.items, tokens.count);
    ast_node_t *node = parser_parse(out_parser);
    if (lex_err && !out_parser->has_error) {
        out_parser->has_error = true;
        ast_node_free(node);
        node = nullptr;
    }
    token_array_free(&tokens);
    return node;
}

void test_parser_simple_command(void) {
    parser_t p;
    ast_node_t *node = parse_str("echo hello world", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_COMMAND);
    ASSERT_EQ(node->as.command.argc, 3);
    ASSERT_STR_EQ(node->as.command.argv[0], "echo");
    ASSERT_STR_EQ(node->as.command.argv[1], "hello");
    ASSERT_STR_EQ(node->as.command.argv[2], "world");
    ASSERT(node->as.command.argv[3] == nullptr);
    ASSERT_EQ(node->as.command.redir_count, 0);

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_redirections_various_positions(void) {
    // 1. Redirection before command word: > out echo hi
    parser_t p1;
    ast_node_t *n1 = parse_str("> out echo hi", &p1);
    ASSERT(!p1.has_error);
    ASSERT(n1 != nullptr);
    ASSERT_EQ(n1->type, NODE_COMMAND);
    ASSERT_EQ(n1->as.command.argc, 2);
    ASSERT_STR_EQ(n1->as.command.argv[0], "echo");
    ASSERT_STR_EQ(n1->as.command.argv[1], "hi");
    ASSERT_EQ(n1->as.command.redir_count, 1);
    ASSERT_EQ(n1->as.command.redirs[0].type, REDIR_OUTPUT);
    ASSERT_STR_EQ(n1->as.command.redirs[0].filename, "out");
    ast_node_free(n1);
    parser_destroy(&p1);

    // 2. Redirections interleaved: < in cat -n >> log
    parser_t p2;
    ast_node_t *n2 = parse_str("< in cat -n >> log", &p2);
    ASSERT(!p2.has_error);
    ASSERT(n2 != nullptr);
    ASSERT_EQ(n2->type, NODE_COMMAND);
    ASSERT_EQ(n2->as.command.argc, 2);
    ASSERT_STR_EQ(n2->as.command.argv[0], "cat");
    ASSERT_STR_EQ(n2->as.command.argv[1], "-n");
    ASSERT_EQ(n2->as.command.redir_count, 2);
    ASSERT_EQ(n2->as.command.redirs[0].type, REDIR_INPUT);
    ASSERT_STR_EQ(n2->as.command.redirs[0].filename, "in");
    ASSERT_EQ(n2->as.command.redirs[1].type, REDIR_APPEND);
    ASSERT_STR_EQ(n2->as.command.redirs[1].filename, "log");
    ast_node_free(n2);
    parser_destroy(&p2);
}

void test_parser_pipeline(void) {
    parser_t p;
    ast_node_t *node = parse_str("cat file | grep foo | wc -l", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_PIPELINE);
    ASSERT_EQ(node->as.pipeline.count, 3);

    // cmd 0: cat file
    ASSERT_EQ(node->as.pipeline.commands[0]->type, NODE_COMMAND);
    ASSERT_STR_EQ(node->as.pipeline.commands[0]->as.command.argv[0], "cat");

    // cmd 1: grep foo
    ASSERT_EQ(node->as.pipeline.commands[1]->type, NODE_COMMAND);
    ASSERT_STR_EQ(node->as.pipeline.commands[1]->as.command.argv[0], "grep");

    // cmd 2: wc -l
    ASSERT_EQ(node->as.pipeline.commands[2]->type, NODE_COMMAND);
    ASSERT_STR_EQ(node->as.pipeline.commands[2]->as.command.argv[0], "wc");

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_logical_operators_associativity(void) {
    // a && b || c -> ((a && b) || c)
    parser_t p;
    ast_node_t *node = parse_str("cmdA && cmdB || cmdC", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_OR);

    // left should be cmdA && cmdB
    ast_node_t *left = node->as.binary.left;
    ASSERT(left != nullptr);
    ASSERT_EQ(left->type, NODE_AND);
    ASSERT_STR_EQ(left->as.binary.left->as.command.argv[0], "cmdA");
    ASSERT_STR_EQ(left->as.binary.right->as.command.argv[0], "cmdB");

    // right should be cmdC
    ast_node_t *right = node->as.binary.right;
    ASSERT(right != nullptr);
    ASSERT_EQ(right->type, NODE_COMMAND);
    ASSERT_STR_EQ(right->as.command.argv[0], "cmdC");

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_precedence_pipeline_over_logical(void) {
    // a | b && c | d -> (a | b) && (c | d)
    parser_t p;
    ast_node_t *node = parse_str("a | b && c | d", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_AND);

    // left is pipeline a | b
    ASSERT_EQ(node->as.binary.left->type, NODE_PIPELINE);
    ASSERT_EQ(node->as.binary.left->as.pipeline.count, 2);

    // right is pipeline c | d
    ASSERT_EQ(node->as.binary.right->type, NODE_PIPELINE);
    ASSERT_EQ(node->as.binary.right->as.pipeline.count, 2);

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_list_sequence_and_background(void) {
    // 1. cmd1 ; cmd2 & cmd3 -> NODE_SEQUENCE(NODE_SEQUENCE(cmd1, NODE_BACKGROUND(cmd2, nullptr)), cmd3)
    parser_t p;
    ast_node_t *node = parse_str("cmd1 ; cmd2 & cmd3", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_SEQUENCE);

    ast_node_t *left = node->as.binary.left;
    ASSERT(left != nullptr);
    ASSERT_EQ(left->type, NODE_SEQUENCE);
    ASSERT_STR_EQ(left->as.binary.left->as.command.argv[0], "cmd1");

    ast_node_t *bg = left->as.binary.right;
    ASSERT(bg != nullptr);
    ASSERT_EQ(bg->type, NODE_BACKGROUND);
    ASSERT_STR_EQ(bg->as.binary.left->as.command.argv[0], "cmd2");
    ASSERT(bg->as.binary.right == nullptr);

    ast_node_t *right = node->as.binary.right;
    ASSERT(right != nullptr);
    ASSERT_EQ(right->type, NODE_COMMAND);
    ASSERT_STR_EQ(right->as.command.argv[0], "cmd3");

    ast_node_free(node);
    parser_destroy(&p);

    // 2. a & b ; c -> NODE_SEQUENCE(NODE_SEQUENCE(NODE_BACKGROUND(a, nullptr), b), c)
    parser_t p2;
    ast_node_t *n2 = parse_str("a & b ; c", &p2);
    ASSERT(!p2.has_error);
    ASSERT(n2 != nullptr);
    ASSERT_EQ(n2->type, NODE_SEQUENCE);

    ast_node_t *l2 = n2->as.binary.left;
    ASSERT(l2 != nullptr);
    ASSERT_EQ(l2->type, NODE_SEQUENCE);
    ASSERT_EQ(l2->as.binary.left->type, NODE_BACKGROUND);
    ASSERT_STR_EQ(l2->as.binary.left->as.binary.left->as.command.argv[0], "a");
    ASSERT(l2->as.binary.left->as.binary.right == nullptr);
    ASSERT_EQ(l2->as.binary.right->type, NODE_COMMAND);
    ASSERT_STR_EQ(l2->as.binary.right->as.command.argv[0], "b");

    ASSERT_EQ(n2->as.binary.right->type, NODE_COMMAND);
    ASSERT_STR_EQ(n2->as.binary.right->as.command.argv[0], "c");

    ast_node_free(n2);
    parser_destroy(&p2);

    // 3. a & b & c -> NODE_SEQUENCE(NODE_SEQUENCE(NODE_BACKGROUND(a, nullptr), NODE_BACKGROUND(b, nullptr)), c)
    parser_t p3;
    ast_node_t *n3 = parse_str("a & b & c", &p3);
    ASSERT(!p3.has_error);
    ASSERT(n3 != nullptr);
    ASSERT_EQ(n3->type, NODE_SEQUENCE);

    ast_node_t *l3 = n3->as.binary.left;
    ASSERT(l3 != nullptr);
    ASSERT_EQ(l3->type, NODE_SEQUENCE);
    ASSERT_EQ(l3->as.binary.left->type, NODE_BACKGROUND);
    ASSERT_STR_EQ(l3->as.binary.left->as.binary.left->as.command.argv[0], "a");
    ASSERT(l3->as.binary.left->as.binary.right == nullptr);
    ASSERT_EQ(l3->as.binary.right->type, NODE_BACKGROUND);
    ASSERT_STR_EQ(l3->as.binary.right->as.binary.left->as.command.argv[0], "b");
    ASSERT(l3->as.binary.right->as.binary.right == nullptr);

    ASSERT_EQ(n3->as.binary.right->type, NODE_COMMAND);
    ASSERT_STR_EQ(n3->as.binary.right->as.command.argv[0], "c");

    ast_node_free(n3);
    parser_destroy(&p3);
}

void test_parser_trailing_separators(void) {
    // Trailing semicolon: cmd ;
    parser_t p1;
    ast_node_t *n1 = parse_str("cmd ;", &p1);
    ASSERT(!p1.has_error);
    ASSERT(n1 != nullptr);
    ASSERT_EQ(n1->type, NODE_COMMAND);
    ASSERT_STR_EQ(n1->as.command.argv[0], "cmd");
    ast_node_free(n1);
    parser_destroy(&p1);

    // Trailing ampersand: cmd &
    parser_t p2;
    ast_node_t *n2 = parse_str("cmd &", &p2);
    ASSERT(!p2.has_error);
    ASSERT(n2 != nullptr);
    ASSERT_EQ(n2->type, NODE_BACKGROUND);
    ASSERT_STR_EQ(n2->as.binary.left->as.command.argv[0], "cmd");
    ASSERT(n2->as.binary.right == nullptr);
    ast_node_free(n2);
    parser_destroy(&p2);
}

void test_parser_subshell(void) {
    // (a ; b) > out
    parser_t p;
    ast_node_t *node = parse_str("(a ; b) > out", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_SUBSHELL);
    ASSERT_EQ(node->as.subshell.redir_count, 1);
    ASSERT_EQ(node->as.subshell.redirs[0].type, REDIR_OUTPUT);
    ASSERT_STR_EQ(node->as.subshell.redirs[0].filename, "out");

    // inside subshell is sequence a ; b
    ast_node_t *body = node->as.subshell.body;
    ASSERT(body != nullptr);
    ASSERT_EQ(body->type, NODE_SEQUENCE);
    ASSERT_STR_EQ(body->as.binary.left->as.command.argv[0], "a");
    ASSERT_STR_EQ(body->as.binary.right->as.command.argv[0], "b");

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_nested_subshell_in_pipeline(void) {
    // (a | b) | (c ; d)
    parser_t p;
    ast_node_t *node = parse_str("(a | b) | (c ; d)", &p);

    ASSERT(!p.has_error);
    ASSERT(node != nullptr);
    ASSERT_EQ(node->type, NODE_PIPELINE);
    ASSERT_EQ(node->as.pipeline.count, 2);

    ASSERT_EQ(node->as.pipeline.commands[0]->type, NODE_SUBSHELL);
    ASSERT_EQ(node->as.pipeline.commands[1]->type, NODE_SUBSHELL);

    ast_node_free(node);
    parser_destroy(&p);
}

void test_parser_empty_and_whitespace(void) {
    parser_t p1;
    ast_node_t *n1 = parse_str("", &p1);
    ASSERT(!p1.has_error);
    ASSERT(n1 == nullptr);
    parser_destroy(&p1);

    parser_t p2;
    ast_node_t *n2 = parse_str("   # comment only\n\n", &p2);
    ASSERT(!p2.has_error);
    ASSERT(n2 == nullptr);
    parser_destroy(&p2);
}

void test_parser_syntax_errors(void) {
    // 1. Missing command after pipe: cmd |
    parser_t p1;
    ast_node_t *n1 = parse_str("cmd |", &p1);
    ASSERT(p1.has_error);
    ASSERT(n1 == nullptr);
    parser_destroy(&p1);

    // 2. Missing command after &&: cmd &&
    parser_t p2;
    ast_node_t *n2 = parse_str("cmd &&", &p2);
    ASSERT(p2.has_error);
    ASSERT(n2 == nullptr);
    parser_destroy(&p2);

    // 3. Consecutive semicolons: a ;; b
    parser_t p3;
    ast_node_t *n3 = parse_str("a ;; b", &p3);
    ASSERT(p3.has_error);
    ASSERT(n3 == nullptr);
    parser_destroy(&p3);

    // 4. Missing target file in redirection: echo >
    parser_t p4;
    ast_node_t *n4 = parse_str("echo >", &p4);
    ASSERT(p4.has_error);
    ASSERT(n4 == nullptr);
    parser_destroy(&p4);

    // 5. Redirection without command words: > out
    parser_t p5;
    ast_node_t *n5 = parse_str("> out", &p5);
    ASSERT(p5.has_error);
    ASSERT(n5 == nullptr);
    parser_destroy(&p5);

    // 6. Unclosed parenthesis: (echo 1
    parser_t p6;
    ast_node_t *n6 = parse_str("(echo 1", &p6);
    ASSERT(p6.has_error);
    ASSERT(n6 == nullptr);
    parser_destroy(&p6);

    // 7. Empty subshell: ()
    parser_t p7;
    ast_node_t *n7 = parse_str("()", &p7);
    ASSERT(p7.has_error);
    ASSERT(n7 == nullptr);
    parser_destroy(&p7);

    // 8. Unexpected closing parenthesis at top level: echo 1 )
    parser_t p8;
    ast_node_t *n8 = parse_str("echo 1 )", &p8);
    ASSERT(p8.has_error);
    ASSERT(n8 == nullptr);
    parser_destroy(&p8);

    // 9. Syntax error in second list item must not return partial AST: a ; b |
    parser_t p9;
    ast_node_t *n9 = parse_str("a ; b |", &p9);
    ASSERT(p9.has_error);
    ASSERT(n9 == nullptr);
    parser_destroy(&p9);

    // 10. Redirection without word after separator: a ; > out
    parser_t p10;
    ast_node_t *n10 = parse_str("a ; > out", &p10);
    ASSERT(p10.has_error);
    ASSERT(n10 == nullptr);
    parser_destroy(&p10);

    // 11. Syntax error inside subshell second item: (a ; b |)
    parser_t p11;
    ast_node_t *n11 = parse_str("(a ; b |)", &p11);
    ASSERT(p11.has_error);
    ASSERT(n11 == nullptr);
    parser_destroy(&p11);

    // 12. Consecutive separators & and ; : a & ; b
    parser_t p12;
    ast_node_t *n12 = parse_str("a & ; b", &p12);
    ASSERT(p12.has_error);
    ASSERT(n12 == nullptr);
    parser_destroy(&p12);
}
