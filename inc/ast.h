#ifndef AST_H
#define AST_H

#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>

typedef enum {
    REDIR_INPUT,
    REDIR_OUTPUT,
    REDIR_APPEND
} redir_type_t;

typedef struct {
    redir_type_t type;
    char *filename;
} redirection_t;

typedef enum {
    NODE_COMMAND,
    NODE_PIPELINE,
    NODE_AND,
    NODE_OR,
    NODE_SEQUENCE,
    NODE_BACKGROUND,
    NODE_SUBSHELL
} ast_node_type_t;

typedef struct ast_node ast_node_t;

struct ast_node {
    ast_node_type_t type;

    union {
        struct {
            char **argv;
            size_t argc;
            redirection_t *redirs;
            size_t redir_count;
        } command;

        struct {
            ast_node_t **commands;
            size_t count;
        } pipeline;

        struct {
            ast_node_t *left;
            ast_node_t *right;
        } binary;

        struct {
            ast_node_t *child;
        } background;

        struct {
            ast_node_t *body;
            redirection_t *redirs;
            size_t redir_count;
        } subshell;
    } as;
};

ast_node_t *ast_node_create_command(char **argv, size_t argc, redirection_t *redirs, size_t redir_count);
ast_node_t *ast_node_create_pipeline(ast_node_t **commands, size_t count);
ast_node_t *ast_node_create_binary(ast_node_type_t type, ast_node_t *left, ast_node_t *right);
ast_node_t *ast_node_create_background(ast_node_t *child);
ast_node_t *ast_node_create_subshell(ast_node_t *body, redirection_t *redirs, size_t redir_count);

redirection_t redirection_create(redir_type_t type, char *filename);
void redirection_free(redirection_t *redir);

void ast_node_free(ast_node_t *node);
void ast_print(const ast_node_t *node, int indent, FILE *stream);
const char *ast_node_type_to_string(ast_node_type_t type);

#endif // AST_H
