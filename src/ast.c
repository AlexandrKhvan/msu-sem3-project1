#include "ast.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

static void print_indent(int indent, FILE *stream);
static void print_redirs(const redirection_t *redirs, size_t count, FILE *stream);
static void format_node(const ast_node_t *node, vector_t *out);
static void format_redirs(const redirection_t *redirs, size_t count, vector_t *out);
static void format_word(const char *word, vector_t *out);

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

ast_node_t *ast_node_create_pipeline(ast_node_t **commands, bool *pipe_stderr, size_t count,
                                     bool negated, bool timed) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = NODE_PIPELINE;
    node->as.pipeline.commands = commands;
    node->as.pipeline.pipe_stderr = pipe_stderr;
    node->as.pipeline.count = count;
    node->as.pipeline.negated = negated;
    node->as.pipeline.timed = timed;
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

ast_node_t *ast_node_create_group(ast_node_t *body, redirection_t *redirs, size_t redir_count) {
    ast_node_t *node = xmalloc(1, sizeof(ast_node_t));
    node->type = NODE_GROUP;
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
            free(node->as.pipeline.pipe_stderr);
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
        case NODE_GROUP:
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
        case NODE_GROUP:
            return "GROUP";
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
            fprintf(stream, "PIPELINE%s%s\n",
                    node->as.pipeline.timed ? " (time)" : "",
                    node->as.pipeline.negated ? " (!)" : "");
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

        case NODE_GROUP:
            fprintf(stream, "GROUP");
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

static const char *redir_op_string(redir_type_t type) {
    switch (type) {
        case REDIR_INPUT:
            return "<";
        case REDIR_OUTPUT:
            return ">";
        case REDIR_APPEND:
            return ">>";
        case REDIR_RDWR:
            return "<>";
        case REDIR_BOTH_OUT:
            return "&>";
        case REDIR_BOTH_APPEND:
            return "&>>";
    }
    return "<";
}

static void print_redirs(const redirection_t *redirs, size_t count, FILE *stream) {
    if (count == 0) {
        return;
    }
    fprintf(stream, " [");
    for (size_t i = 0; i < count; ++i) {
        fprintf(stream, "%s%s \"%s\"",
                i > 0 ? ", " : "",
                redir_op_string(redirs[i].type),
                redirs[i].filename ? redirs[i].filename : "");
    }
    fprintf(stream, "]");
}

char *ast_to_string(const ast_node_t *node) {
    vector_t out = vector_init(sizeof(char));
    string_append(&out, "", 0);
    if (node) {
        format_node(node, &out);
    }
    return vector_take(&out);
}

static void format_word(const char *word, vector_t *out) {
    if (!word || !*word) {
        string_append(out, "''", 2);
        return;
    }
    bool needs_quotes = false;
    for (size_t i = 0; word[i]; ++i) {
        if (strchr(" \t\n|&;()<>'\"\\", word[i])) {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        string_append(out, word, strlen(word));
        return;
    }
    string_append(out, "'", 1);
    for (size_t i = 0; word[i]; ++i) {
        if (word[i] == '\'') {
            string_append(out, "'\\''", 4);
        } else {
            string_append(out, &word[i], 1);
        }
    }
    string_append(out, "'", 1);
}

static void format_redirs(const redirection_t *redirs, size_t count, vector_t *out) {
    for (size_t i = 0; i < count; ++i) {
        const char *op = redir_op_string(redirs[i].type);
        string_append(out, " ", 1);
        string_append(out, op, strlen(op));
        string_append(out, " ", 1);
        format_word(redirs[i].filename, out);
    }
}

static void format_node(const ast_node_t *node, vector_t *out) {
    if (!node) {
        return;
    }
    switch (node->type) {
        case NODE_COMMAND:
            for (size_t i = 0; i < node->as.command.argc; ++i) {
                if (i > 0) {
                    string_append(out, " ", 1);
                }
                format_word(node->as.command.argv[i], out);
            }
            format_redirs(node->as.command.redirs, node->as.command.redir_count, out);
            break;
        case NODE_PIPELINE:
            if (node->as.pipeline.timed) {
                string_append(out, "time ", 5);
            }
            if (node->as.pipeline.negated) {
                string_append(out, "! ", 2);
            }
            for (size_t i = 0; i < node->as.pipeline.count; ++i) {
                if (i > 0) {
                    bool err = node->as.pipeline.pipe_stderr && node->as.pipeline.pipe_stderr[i - 1];
                    string_append(out, err ? " |& " : " | ", err ? 4 : 3);
                }
                format_node(node->as.pipeline.commands[i], out);
            }
            break;
        case NODE_AND:
            format_node(node->as.binary.left, out);
            string_append(out, " && ", 4);
            format_node(node->as.binary.right, out);
            break;
        case NODE_OR:
            format_node(node->as.binary.left, out);
            string_append(out, " || ", 4);
            format_node(node->as.binary.right, out);
            break;
        case NODE_SEQUENCE:
            format_node(node->as.binary.left, out);
            string_append(out, " ; ", 3);
            format_node(node->as.binary.right, out);
            break;
        case NODE_BACKGROUND:
            format_node(node->as.background.child, out);
            string_append(out, " &", 2);
            break;
        case NODE_SUBSHELL:
            string_append(out, "(", 1);
            format_node(node->as.subshell.body, out);
            string_append(out, ")", 1);
            format_redirs(node->as.subshell.redirs, node->as.subshell.redir_count, out);
            break;
        case NODE_GROUP:
            string_append(out, "{ ", 2);
            format_node(node->as.subshell.body, out);
            string_append(out, "; }", 3);
            format_redirs(node->as.subshell.redirs, node->as.subshell.redir_count, out);
            break;
    }
}
