/* Constructors take ownership; allocation failure terminates the process; destruction is recursive. */
#include "ast.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

static void print_indent(int indent, FILE *stream);
static void print_redirs(const redirection_t *redirs, size_t count, FILE *stream);

ast_node_t *ast_node_create_background(ast_node_t *child) {
    ast_node_t *node = xmalloc(1, sizeof(*node));
    node->type = NODE_BACKGROUND;
    node->as.background.child = child;
    return node;
}

redirection_t redirection_create(redir_type_t type, char *filename) {
    redirection_t r = {
        .type = type,
        .filename = filename
    };
    return r;
}

void redirection_free(redirection_t *redir) {
    if (!redir) {
        return;
    }
    if (redir->filename) {
        free(redir->filename);
        redir->filename = nullptr;
    }
}

ast_node_t *ast_node_create_command(char **argv, size_t argc, redirection_t *redirs, size_t redir_count) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = NODE_COMMAND;
    node->as.command.argv = argv;
    node->as.command.argc = argc;
    node->as.command.redirs = redirs;
    node->as.command.redir_count = redir_count;
    return node;
}

ast_node_t *ast_node_create_pipeline(ast_node_t **commands, size_t count) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = NODE_PIPELINE;
    node->as.pipeline.commands = commands;
    node->as.pipeline.count = count;
    return node;
}

ast_node_t *ast_node_create_binary(ast_node_type_t type, ast_node_t *left, ast_node_t *right) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = type;
    node->as.binary.left = left;
    node->as.binary.right = right;
    return node;
}

ast_node_t *ast_node_create_subshell(ast_node_t *body, redirection_t *redirs, size_t redir_count) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = NODE_SUBSHELL;
    node->as.subshell.body = body;
    node->as.subshell.redirs = redirs;
    node->as.subshell.redir_count = redir_count;
    return node;
}

void ast_node_free(ast_node_t *node) {
    if (!node) {
        return;
    }

    switch (node->type) {
        case NODE_COMMAND:
            if (node->as.command.argv) {
                for (size_t i = 0; i < node->as.command.argc; ++i) {
                    if (node->as.command.argv[i]) {
                        free(node->as.command.argv[i]);
                    }
                }
                free(node->as.command.argv);
            }
            if (node->as.command.redirs) {
                for (size_t i = 0; i < node->as.command.redir_count; ++i) {
                    redirection_free(&node->as.command.redirs[i]);
                }
                free(node->as.command.redirs);
            }
            break;

        case NODE_PIPELINE:
            if (node->as.pipeline.commands) {
                for (size_t i = 0; i < node->as.pipeline.count; ++i) {
                    ast_node_free(node->as.pipeline.commands[i]);
                }
                free(node->as.pipeline.commands);
            }
            break;

        case NODE_AND:
        case NODE_OR:
        case NODE_SEQUENCE:
            ast_node_free(node->as.binary.left);
            ast_node_free(node->as.binary.right);
            break;

        case NODE_BACKGROUND:
            ast_node_free(node->as.background.child);
            break;

        case NODE_SUBSHELL:
            ast_node_free(node->as.subshell.body);
            if (node->as.subshell.redirs) {
                for (size_t i = 0; i < node->as.subshell.redir_count; ++i) {
                    redirection_free(&node->as.subshell.redirs[i]);
                }
                free(node->as.subshell.redirs);
            }
            break;
    }

    free(node);
}

const char *ast_node_type_to_string(ast_node_type_t type) {
    switch (type) {
        case NODE_COMMAND:
            return "COMMAND";
        case NODE_PIPELINE:
            return "PIPELINE";
        case NODE_AND:
            return "AND";
        case NODE_OR:
            return "OR";
        case NODE_SEQUENCE:
            return "SEQUENCE";
        case NODE_BACKGROUND:
            return "BACKGROUND";
        case NODE_SUBSHELL:
            return "SUBSHELL";
        default:
            return "UNKNOWN";
    }
}

void ast_print(const ast_node_t *node, int indent, FILE *stream) {
    if (!node) {
        return;
    }

    print_indent(indent, stream);

    switch (node->type) {
        case NODE_COMMAND:
            fprintf(stream, "COMMAND:");
            for (size_t i = 0; i < node->as.command.argc; ++i) {
                fprintf(stream, " \"%s\"", node->as.command.argv[i]);
            }
            print_redirs(node->as.command.redirs, node->as.command.redir_count, stream);
            fprintf(stream, "\n");
            break;

        case NODE_PIPELINE:
            fprintf(stream, "PIPELINE\n");
            for (size_t i = 0; i < node->as.pipeline.count; ++i) {
                ast_print(node->as.pipeline.commands[i], indent + 1, stream);
            }
            break;

        case NODE_AND:
            fprintf(stream, "AND (&&)\n");
            ast_print(node->as.binary.left, indent + 1, stream);
            ast_print(node->as.binary.right, indent + 1, stream);
            break;

        case NODE_OR:
            fprintf(stream, "OR (||)\n");
            ast_print(node->as.binary.left, indent + 1, stream);
            ast_print(node->as.binary.right, indent + 1, stream);
            break;

        case NODE_SEQUENCE:
            fprintf(stream, "SEQUENCE (;)\n");
            ast_print(node->as.binary.left, indent + 1, stream);
            if (node->as.binary.right) {
                ast_print(node->as.binary.right, indent + 1, stream);
            }
            break;

        case NODE_BACKGROUND:
            fprintf(stream, "BACKGROUND (&)\n");
            ast_print(node->as.background.child, indent + 1, stream);
            break;

        case NODE_SUBSHELL:
            fprintf(stream, "SUBSHELL");
            print_redirs(node->as.subshell.redirs, node->as.subshell.redir_count, stream);
            fprintf(stream, "\n");
            ast_print(node->as.subshell.body, indent + 1, stream);
            break;
    }
}

static void print_indent(int indent, FILE *stream) {
    for (int i = 0; i < indent; ++i) {
        fprintf(stream, "  ");
    }
}

static void print_redirs(const redirection_t *redirs, size_t count, FILE *stream) {
    if (count == 0) {
        return;
    }
    fprintf(stream, " [");
    for (size_t i = 0; i < count; ++i) {
        const char *op = "<";
        if (redirs[i].type == REDIR_OUTPUT) {
            op = ">";
        } else if (redirs[i].type == REDIR_APPEND) {
            op = ">>";
        }
        fprintf(stream, "%s%s \"%s\"", i > 0 ? ", " : "", op, redirs[i].filename ? redirs[i].filename : "");
    }
    fprintf(stream, "]");
}
