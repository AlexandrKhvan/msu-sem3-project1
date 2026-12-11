#include "test_framework.h"
#include "ast.h"
#include "completion.h"
#include "history.h"
#include "lexer.h"
#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static ast_node_t *parse_ok(const char *src) {
    bool lex_err = false;
    token_array_t tokens = lexer_tokenize_all(src, &lex_err);
    if (lex_err) {
        token_array_free(&tokens);
        return nullptr;
    }
    parser_t p = parser_init(tokens.items, tokens.count);
    ast_node_t *root = parser_parse(&p);
    bool err = p.has_error;
    parser_destroy(&p);
    token_array_free(&tokens);
    if (err) {
        ast_node_free(root);
        return nullptr;
    }
    return root;
}

static bool parse_fails(const char *src) {
    bool lex_err = false;
    token_array_t tokens = lexer_tokenize_all(src, &lex_err);
    if (lex_err) {
        token_array_free(&tokens);
        return true;
    }
    parser_t p = parser_init(tokens.items, tokens.count);
    ast_node_t *root = parser_parse(&p);
    bool err = p.has_error && !p.incomplete && root == nullptr;
    ast_node_free(root);
    parser_destroy(&p);
    token_array_free(&tokens);
    return err;
}

void test_addon6_parser_group_and_negate(void) {
    ast_node_t *root = parse_ok("! a | b");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_PIPELINE);
    ASSERT(root->as.pipeline.negated);
    ASSERT(!root->as.pipeline.timed);
    ASSERT_EQ(root->as.pipeline.count, 2);
    char *s = ast_to_string(root);
    ASSERT_STR_EQ(s, "! a | b");
    free(s);
    ast_node_free(root);

    root = parse_ok("time a | b");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_PIPELINE);
    ASSERT(!root->as.pipeline.negated);
    ASSERT(root->as.pipeline.timed);
    ASSERT_EQ(root->as.pipeline.count, 2);
    s = ast_to_string(root);
    ASSERT_STR_EQ(s, "time a | b");
    free(s);
    ast_node_free(root);

    root = parse_ok("time ! false");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_PIPELINE);
    ASSERT(root->as.pipeline.timed);
    ASSERT(root->as.pipeline.negated);
    ASSERT_EQ(root->as.pipeline.count, 1);
    s = ast_to_string(root);
    ASSERT_STR_EQ(s, "time ! false");
    free(s);
    ast_node_free(root);

    root = parse_ok("{ echo a; echo b; } > out");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_GROUP);
    ASSERT_EQ(root->as.subshell.body->type, NODE_SEQUENCE);
    ASSERT_EQ(root->as.subshell.redir_count, 1);
    s = ast_to_string(root);
    ASSERT_STR_EQ(s, "{ echo a ; echo b; } > out");
    free(s);
    ast_node_free(root);

    root = parse_ok("echo ! time { }");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_COMMAND);
    ASSERT_EQ(root->as.command.argc, 5);
    ASSERT_STR_EQ(root->as.command.argv[1], "!");
    ASSERT_STR_EQ(root->as.command.argv[2], "time");
    ASSERT_STR_EQ(root->as.command.argv[3], "{");
    ASSERT_STR_EQ(root->as.command.argv[4], "}");
    ast_node_free(root);

    root = parse_ok("'!' arg");
    ASSERT(root != nullptr);
    ASSERT_EQ(root->type, NODE_COMMAND);
    ASSERT_STR_EQ(root->as.command.argv[0], "!");
    ast_node_free(root);

    {
        bool lex_err = false;
        token_array_t tokens = lexer_tokenize_all("{ echo a }", &lex_err);
        ASSERT(!lex_err);
        parser_t p = parser_init(tokens.items, tokens.count);
        ast_node_t *unclosed = parser_parse(&p);
        ASSERT(unclosed == nullptr);
        ASSERT(p.has_error);
        ASSERT(p.incomplete);
        parser_destroy(&p);
        token_array_free(&tokens);
    }

    ASSERT(parse_fails("{ }"));
    ASSERT(parse_fails("{ ; }"));
    ASSERT(parse_fails("}"));
    ASSERT(parse_fails("! ;"));
    ASSERT(parse_fails("time ;"));
    ASSERT(parse_fails("time ! ;"));
    ASSERT(parse_fails("echo a | ! echo b"));
    ASSERT(parse_fails("echo a | time echo b"));
}

void test_addon2_history_storage(void) {
    char tmpl[] = "/tmp/mysh_hist_test_XXXXXX";
    char *dir = mkdtemp(tmpl);
    ASSERT(dir != nullptr);

    const char *old_home_orig = getenv("HOME");
    char *old_home = old_home_orig ? strdup(old_home_orig) : nullptr;
    ASSERT_EQ(setenv("HOME", dir, 1), 0);

    history_init();
    ASSERT_EQ(history_count(), 0);
    history_add("echo first");
    history_add("echo second match");
    history_add("pwd");
    history_add("echo fourth match");
    ASSERT_EQ(history_count(), 4);
    ASSERT_STR_EQ(history_get(0), "echo first");
    ASSERT_STR_EQ(history_get(3), "echo fourth match");
    ASSERT_EQ(history_search_backward("match", 3), 3);
    ASSERT_EQ(history_search_backward("match", 2), 1);
    ASSERT_EQ(history_search_backward("match", 0), -1);
    ASSERT_EQ(history_search_backward("missing", 3), -1);
    history_cleanup();

    history_init();
    ASSERT_EQ(history_count(), 4);
    ASSERT_STR_EQ(history_get(1), "echo second match");
    history_cleanup();

    char path[256];
    snprintf(path, sizeof(path), "%s/.mysh_history", dir);
    FILE *fp = fopen(path, "w");
    ASSERT(fp != nullptr);
    for (int i = 1; i <= HISTORY_MAX_ENTRIES + 50; ++i) {
        fprintf(fp, "cmd_%d\n", i);
    }
    fclose(fp);

    history_init();
    ASSERT_EQ(history_count(), HISTORY_MAX_ENTRIES);
    ASSERT_STR_EQ(history_get(0), "cmd_51");
    ASSERT_STR_EQ(history_get(HISTORY_MAX_ENTRIES - 1), "cmd_1050");
    history_cleanup();

    history_init();
    ASSERT_EQ(history_count(), HISTORY_MAX_ENTRIES);
    ASSERT_STR_EQ(history_get(0), "cmd_51");
    history_cleanup();

    unlink(path);
    rmdir(dir);
    if (old_home) {
        setenv("HOME", old_home, 1);
        free(old_home);
    } else {
        unsetenv("HOME");
    }
}

void test_addon5_completion(void) {
    char bin_tmpl[] = "/tmp/mysh_path_test_XXXXXX";
    char *bin_dir = mkdtemp(bin_tmpl);
    ASSERT(bin_dir != nullptr);
    char fake_exe[256];
    snprintf(fake_exe, sizeof(fake_exe), "%s/mysh_custom_tool", bin_dir);
    FILE *ef = fopen(fake_exe, "w");
    ASSERT(ef != nullptr);
    fclose(ef);
    ASSERT_EQ(chmod(fake_exe, 0755), 0);

    const char *old_path_orig = getenv("PATH");
    char *old_path = old_path_orig ? strdup(old_path_orig) : nullptr;
    ASSERT_EQ(setenv("PATH", bin_dir, 1), 0);

    completion_result_t res = completion_find("uma", 3);
    ASSERT_EQ(res.word_start, 0);
    ASSERT_EQ(res.items.count, 1);
    const completion_item_t *items = res.items.data;
    ASSERT_STR_EQ(items[0].text, "umask");
    ASSERT(!items[0].is_dir);
    completion_free(&res);

    res = completion_find("mysh_cus", 8);
    ASSERT_EQ(res.word_start, 0);
    ASSERT_EQ(res.items.count, 1);
    items = res.items.data;
    ASSERT_STR_EQ(items[0].text, "mysh_custom_tool");
    completion_free(&res);

    res = completion_find("echo a | his", 12);
    ASSERT_EQ(res.word_start, 9);
    ASSERT_EQ(res.items.count, 1);
    items = res.items.data;
    ASSERT_STR_EQ(items[0].text, "history");
    completion_free(&res);

    res = completion_find("time ! uli", 10);
    ASSERT_EQ(res.word_start, 7);
    ASSERT_EQ(res.items.count, 1);
    items = res.items.data;
    ASSERT_STR_EQ(items[0].text, "ulimit");
    completion_free(&res);

    unlink(fake_exe);
    rmdir(bin_dir);
    if (old_path) {
        setenv("PATH", old_path, 1);
        free(old_path);
    } else {
        unsetenv("PATH");
    }

    char tmpl[] = "/tmp/mysh_comp_test_XXXXXX";
    char *dir = mkdtemp(tmpl);
    ASSERT(dir != nullptr);

    char p1[256], p2[256], p3[256], p4[256];
    snprintf(p1, sizeof(p1), "%s/alpha_one.txt", dir);
    snprintf(p2, sizeof(p2), "%s/alpha_two.txt", dir);
    snprintf(p3, sizeof(p3), "%s/sub_dir", dir);
    snprintf(p4, sizeof(p4), "%s/.hidden_file", dir);
    FILE *f = fopen(p1, "w");
    ASSERT(f != nullptr);
    fclose(f);
    f = fopen(p2, "w");
    ASSERT(f != nullptr);
    fclose(f);
    f = fopen(p4, "w");
    ASSERT(f != nullptr);
    fclose(f);
    ASSERT_EQ(mkdir(p3, 0755), 0);

    char line[512];
    snprintf(line, sizeof(line), "cat %s/al", dir);
    res = completion_find(line, strlen(line));
    ASSERT_EQ(res.items.count, 2);
    char expected_lcp[256];
    snprintf(expected_lcp, sizeof(expected_lcp), "%s/alpha_", dir);
    ASSERT_STR_EQ(res.common_prefix, expected_lcp);
    completion_free(&res);

    snprintf(line, sizeof(line), "cd %s/sub", dir);
    res = completion_find(line, strlen(line));
    ASSERT_EQ(res.items.count, 1);
    items = res.items.data;
    ASSERT(items[0].is_dir);
    ASSERT_STR_EQ(items[0].display, "sub_dir");
    completion_free(&res);

    snprintf(line, sizeof(line), "ls %s/", dir);
    res = completion_find(line, strlen(line));
    ASSERT_EQ(res.items.count, 3);
    completion_free(&res);

    snprintf(line, sizeof(line), "ls %s/.h", dir);
    res = completion_find(line, strlen(line));
    ASSERT_EQ(res.items.count, 1);
    items = res.items.data;
    ASSERT_STR_EQ(items[0].display, ".hidden_file");
    completion_free(&res);

    unlink(p1);
    unlink(p2);
    unlink(p4);
    rmdir(p3);
    rmdir(dir);
}
