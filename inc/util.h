#ifndef UTIL_H
#define UTIL_H
#include <stdbool.h>
#include <stddef.h>

typedef void (*element_free_fn)(void *element);
void xcheck(bool condition, const char *message);
size_t xmul(size_t count, size_t size);
void *xmalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t count, size_t size);
char *xstrdup(const char *text);
typedef struct {
    void *data;
    size_t count;
    size_t capacity;
    size_t element_size;
} vector_t;

vector_t vector_init(size_t element_size);
void vector_reserve(vector_t *v, size_t count);
void vector_push(vector_t *v, const void *element);
void vector_destroy(vector_t *v, element_free_fn destroy);
void *vector_take(vector_t *v);

void string_append(vector_t *v, const char *text, size_t length);
void free_string_element(void *element);
#endif
