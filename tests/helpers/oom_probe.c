/* Each injected failure must terminate its child with status 1. */
#include "lexer.h"
#include "parser.h"
#include "util.h"
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static size_t allocation, fail_at;
void *__real_malloc(size_t size);
void *__real_realloc(void *ptr, size_t size);

void *__wrap_malloc(size_t size) {
    return ++allocation == fail_at ? nullptr : __real_malloc(size);
}
void *__wrap_realloc(void *ptr, size_t size) {
    return ++allocation == fail_at ? nullptr : __real_realloc(ptr, size);
}

static int wait_child(pid_t child) {
    int status;
    pid_t result;
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    assert(result == child && WIFEXITED(status));
    return WEXITSTATUS(status);
}

int main(void) {
    const char *inputs[] = {"(a x >out | b) && c & d ; e", "a ; b |", "echo 'unfinished", ">out"};
    size_t runs = 0;
    for (size_t input = 0; input < sizeof(inputs) / sizeof(*inputs); ++input) {
        for (fail_at = 1; ; ++fail_at) {
            pid_t child = fork();
            assert(child >= 0);
            if (!child) {
                allocation = 0;
                bool lex_error;
                token_array_t tokens = lexer_tokenize_all(inputs[input], &lex_error);
                parser_t parser = parser_init(tokens.items, tokens.count);
                ast_node_t *root = lex_error ? nullptr : parser_parse(&parser);
                ast_node_free(root);
                parser_destroy(&parser);
                token_array_free(&tokens);
                /* Reaching this point means no allocation failed. */
                assert(allocation < fail_at);
                _Exit(0);
            }
            int status = wait_child(child);
            assert(status == 0 || status == 1);
            runs++;
            if (!status) break;
        }
    }
    pid_t child = fork();
    assert(child >= 0);
    if (!child) { xmul(SIZE_MAX, 2); _Exit(99); }
    assert(wait_child(child) == 1);
    printf("Fatal allocation policy: %zu injection runs and overflow check passed\n", runs);
    return 0;
}
