/* Shared containers: the vector owns its buffer; callers own element payloads. */
#ifndef UTIL_H
#define UTIL_H
#include <stdbool.h>
#include <stddef.h>

typedef void (*element_free_fn)(void *element);
/* Fatal allocation policy: diagnostic + exit(1), never a failed allocation. */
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
/* Copies one element. Its address must not point into this vector. */
void vector_push(vector_t *v, const void *element);
void vector_destroy(vector_t *v, element_free_fn destroy);
void *vector_take(vector_t *v);

/* A char vector whose count includes its terminating NUL. */
/* text must not alias the vector buffer. */
void string_append(vector_t *v, const char *text, size_t length);
void free_string_element(void *element);
#endif
