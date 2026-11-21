#include "test_framework.h"
#include "lexer.h"
#include "parser.h"
#include "shell.h"

void test_stage0_unsupported_lexical_syntax(void) {
    const char *cases[] = {
        "echo $HOME", "echo ${HOME}", "echo $?", "echo $$", "echo $1",
        "echo $(pwd)", "echo $((1+2))", "echo *", "echo file?.c", "echo [abc]",
        "echo [!a]", "echo [^a]", "echo [\"]\"]", "echo [\"!\"]", "echo []]",
        "echo ~", "cd ~/tmp", "cat 2>out", "cat 123>>out", "cat 0<input",
        "cat {fd}>out", "cat <<EOF", "cat <<<word", "cat <>file", "cat >&1",
        "cat <&0", "cat >|file", "cat &>file", "cat |& next",
        "cat <(echo x)", "cat >(echo x)", "a ;; b", "a ;& b",
        "echo $\\\nHOME", "cat 2\\\n>out", "cat <\\\n<EOF", "cat &\\\n>out"
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        bool error;
        token_array_t t = lexer_tokenize_all(cases[i], &error);
        ASSERT(error);
        ASSERT(!t.incomplete);
        ASSERT_EQ(t.items[t.count - 1].type, TOKEN_ERROR);
        token_array_free(&t);
    }
}

void test_stage0_literal_words(void) {
    const char *cases[] = {
        "echo '$HOME' '${HOME}' '$(pwd)'", "echo \"$HOME\" \"$?\"",
        "echo \\$HOME \\* \\? \\~ \\[abc\\]", "echo '*' \"?\" '[abc]' '~'",
        "echo pre~fix cost$ [] [ [!] [^]", "echo a\"*\"b",
        "echo 2 >out", "echo '2'>out", "echo 2\"\">out", "echo \\2>out",
        "echo foo2>out", "echo A=1 if while for export alias",
        "echo >if", ">out echo A=1", "'if' arg", "i\\f arg",
        "echo /dev/tcp/host/80", "echo [a\\]", "echo [a\"]\"",
        "echo [\"!\""
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        bool error;
        token_array_t t = lexer_tokenize_all(cases[i], &error);
        ASSERT(!error);
        parser_t p = parser_init(t.items, t.count);
        ast_node_t *root = parser_parse(&p);
        ASSERT(!p.has_error);
        ASSERT(root != nullptr);
        ast_node_free(root);
        parser_destroy(&p);
        token_array_free(&t);
    }
}

void test_stage0_contextual_syntax(void) {
    const char *cases[] = {
        "A=1 echo hi", "A='1' echo hi", "_A2=1", "A+=1", ">out A=1 echo hi",
        "if true", "while true", "for x in a", "{ echo a ; }", "! true",
        "function f", "f() (echo hi)", "export A=1", "set -x", "unset A",
        "alias a=b", "trap x INT", "a ; export A=1", "a && while true",
        "(a ; A=1)", "echo > /dev/tcp/host/80", "cat < '/dev/udp/host/1'"
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        bool error;
        token_array_t t = lexer_tokenize_all(cases[i], &error);
        parser_t p = parser_init(t.items, t.count);
        ast_node_t *root = parser_parse(&p);
        ASSERT(root == nullptr);
        ASSERT(p.has_error);
        ASSERT(!p.incomplete);
        parser_destroy(&p);
        token_array_free(&t);
    }
}

void test_stage0_word_metadata(void) {
    bool error;
    token_array_t t = lexer_tokenize_all("A='1' A\\=1 'A'=1 A=1 if 'if' 2\"\"", &error);
    ASSERT(!error);
    ASSERT(t.items[0].assignment && t.items[0].quoted);
    ASSERT(!t.items[1].assignment && t.items[1].quoted);
    ASSERT(!t.items[2].assignment && t.items[2].quoted);
    ASSERT(t.items[3].assignment && !t.items[3].quoted);
    ASSERT(!t.items[4].quoted);
    ASSERT(t.items[5].quoted);
    ASSERT(t.items[6].quoted);
    token_array_free(&t);
}

void test_stage0_shell_status(void) {
    shell_state_t s = shell_init(false);
    ASSERT_EQ(s.last_status, 0);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_COMMAND, 1 }));
    ASSERT_EQ(s.last_status, 1);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_EMPTY, 0 }));
    ASSERT_EQ(s.last_status, 1);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_NEED_MORE, 0 }));
    ASSERT_EQ(s.last_status, 1);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_COMMAND, 2 }));
    ASSERT_EQ(s.last_status, 2);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_COMMAND, 0 }));
    ASSERT_EQ(s.last_status, 0);
    ASSERT(shell_record_result(&s, (process_result_t){ RESULT_SYNTAX_ERROR, 2 }));
    s = shell_init(true);
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_SYNTAX_ERROR, 2 }));
    ASSERT(!shell_record_result(&s, (process_result_t){ RESULT_EMPTY, 0 }));
    ASSERT_EQ(s.last_status, 2);
    ASSERT(shell_record_result(&s, (process_result_t){ RESULT_INPUT_ERROR, 1 }));
    s.exit_requested = true;
    ASSERT(shell_record_result(&s, (process_result_t){ RESULT_EMPTY, 0 }));
}
