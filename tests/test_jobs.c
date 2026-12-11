#include "test_framework.h"
#include "ast.h"
#include "executor.h"
#include "jobs.h"
#include "lexer.h"
#include "parser.h"
#include "signals.h"
#include "util.h"
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static ast_node_t *parse_command_str(const char *input) {
    bool lex_err = false;
    token_array_t tokens = lexer_tokenize_all(input, &lex_err);
    if (lex_err) {
        token_array_free(&tokens);
        return nullptr;
    }
    parser_t parser = parser_init(tokens.items, tokens.count);
    ast_node_t *root = parser_parse(&parser);
    if (parser.has_error) {
        ast_node_free(root);
        root = nullptr;
    }
    parser_destroy(&parser);
    token_array_free(&tokens);
    return root;
}

void test_jobs_signal_parse(void) {
    ASSERT_EQ(signal_parse("0"), 0);
    ASSERT_EQ(signal_parse("9"), 9);
    ASSERT_EQ(signal_parse("15"), 15);
    ASSERT_EQ(signal_parse("TERM"), SIGTERM);
    ASSERT_EQ(signal_parse("SIGTERM"), SIGTERM);
    ASSERT_EQ(signal_parse("term"), SIGTERM);
    ASSERT_EQ(signal_parse("sigkill"), SIGKILL);
    ASSERT_EQ(signal_parse("KILL"), SIGKILL);
    ASSERT_EQ(signal_parse("INT"), SIGINT);
    ASSERT_EQ(signal_parse("HUP"), SIGHUP);
    ASSERT_EQ(signal_parse("QUIT"), SIGQUIT);
    ASSERT_EQ(signal_parse("TSTP"), SIGTSTP);
    ASSERT_EQ(signal_parse("STOP"), SIGSTOP);
    ASSERT_EQ(signal_parse("CONT"), SIGCONT);
    ASSERT_EQ(signal_parse("USR1"), SIGUSR1);
    ASSERT_EQ(signal_parse("USR2"), SIGUSR2);

    ASSERT_EQ(signal_parse(""), -1);
    ASSERT_EQ(signal_parse(nullptr), -1);
    ASSERT_EQ(signal_parse("-1"), -1);
    ASSERT_EQ(signal_parse("999"), -1);
    ASSERT_EQ(signal_parse("15x"), -1);
    ASSERT_EQ(signal_parse("SIGFAKE"), -1);
}

void test_jobs_ast_to_string(void) {
    ast_node_t *n1 = parse_command_str("sleep 10");
    char *s1 = ast_to_string(n1);
    ASSERT_STR_EQ(s1, "sleep 10");
    free(s1);
    ast_node_free(n1);

    ast_node_t *n2 = parse_command_str("cat < in | grep 'a b' >> out");
    char *s2 = ast_to_string(n2);
    ASSERT_STR_EQ(s2, "cat < in | grep 'a b' >> out");
    free(s2);
    ast_node_free(n2);

    ast_node_t *n3 = parse_command_str("(a && b) || c");
    char *s3 = ast_to_string(n3);
    ASSERT_STR_EQ(s3, "(a && b) || c");
    free(s3);
    ast_node_free(n3);

    ast_node_t *n4 = parse_command_str("cmd <> rw &> both &>> more |& cat");
    ASSERT(n4 != nullptr);
    ASSERT_EQ(n4->type, NODE_PIPELINE);
    ASSERT(n4->as.pipeline.pipe_stderr[0]);
    ASSERT(!n4->as.pipeline.pipe_stderr[1]);
    char *s4 = ast_to_string(n4);
    ASSERT_STR_EQ(s4, "cmd <> rw &> both &>> more |& cat");
    free(s4);
    ast_node_free(n4);
}

void test_jobs_background_and_wait_unit(void) {
    jobs_init(false);
    shell_state_t shell = shell_init(false);

    ast_node_t *bg = parse_command_str("/bin/sh -c 'exit 42' &");
    ASSERT_EQ(executor_run(bg, &shell), 0);
    ast_node_free(bg);

    ASSERT_EQ(jobs_wait_target("%1"), 42);
    ASSERT_EQ(jobs_wait_all(), 0);

    ast_node_t *bg2 = parse_command_str("/bin/true &");
    ASSERT_EQ(executor_run(bg2, &shell), 0);
    ast_node_free(bg2);
    ASSERT_EQ(jobs_wait_target("%1"), 0);

    int st;
    ASSERT_EQ(waitpid(-1, &st, WNOHANG), -1);
    ASSERT_EQ(errno, ECHILD);

    jobs_cleanup();
}

void test_jobs_id_reuse_and_cleanup(void) {
    jobs_init(false);
    pid_t p1 = 100001, p2 = 100002;
    int id1 = jobs_add(p1, &p1, 1, xstrdup("cmd1"), true);
    int id2 = jobs_add(p2, &p2, 1, xstrdup("cmd2"), true);
    ASSERT_EQ(id1, 1);
    ASSERT_EQ(id2, 2);
    ASSERT(!jobs_has_stopped());
    ASSERT_EQ(jobs_disown("%1"), 0);
    int id_reused = jobs_add(p1, &p1, 1, xstrdup("cmd_reused"), true);
    ASSERT_EQ(id_reused, 1);
    jobs_cleanup();

    jobs_init(false);
    int id3 = jobs_add(p1, &p1, 1, xstrdup("cmd3"), true);
    ASSERT_EQ(id3, 1);
    jobs_cleanup();
}
