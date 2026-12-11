#include "util.h"
#include "common.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void xcheck(bool condition, const char *message) {
    if (!condition) {
        shell_error("%s", message);
        exit(SHELL_EXIT_FAILURE);
    }
}

size_t xmul(size_t count, size_t size) {
    assert(size > 0);
    xcheck(count <= SIZE_MAX / size, "allocation size overflow");
    return count * size;
}

void *xmalloc(size_t count, size_t size) {
    size_t bytes = xmul(count, size);
    if (!bytes) {
        return nullptr;
    }
    void *ptr = malloc(bytes);
    xcheck(ptr != nullptr, "out of memory");
    return ptr;
}

void *xrealloc(void *ptr, size_t count, size_t size) {
    size_t bytes = xmul(count, size);
    if (!bytes) {
        free(ptr);
        return nullptr;
    }
    void *result = realloc(ptr, bytes);
    xcheck(result != nullptr, "out of memory");
    return result;
}

char *xstrdup(const char *text) {
    size_t length = strlen(text);
    xcheck(length < SIZE_MAX, "allocation size overflow");
    char *copy = xmalloc(length + 1, 1);
    memcpy(copy, text, length + 1);
    return copy;
}

vector_t vector_init(size_t element_size) {
    assert(element_size > 0);
    return (vector_t){ .element_size = element_size };
}

void vector_reserve(vector_t *v, size_t count) {
    xmul(count, v->element_size);
    if (count <= v->capacity) {
        return;
    }
    size_t limit = SIZE_MAX / v->element_size;
    size_t capacity = v->capacity ? v->capacity : 8;
    if (capacity > limit) {
        capacity = count;
    }
    while (capacity < count) {
        if (capacity > limit / 2) {
            capacity = count;
            break;
        }
        capacity *= 2;
    }
    v->data = xrealloc(v->data, capacity, v->element_size);
    v->capacity = capacity;
}

void vector_push(vector_t *v, const void *element) {
    xcheck(v->count < SIZE_MAX, "vector size overflow");
    vector_reserve(v, v->count + 1);
    memcpy((char *)v->data + v->count * v->element_size, element, v->element_size);
    v->count++;
}

void vector_destroy(vector_t *v, element_free_fn destroy) {
    if (destroy) {
        for (size_t i = 0; i < v->count; ++i) {
            destroy((char *)v->data + i * v->element_size);
        }
    }
    free(v->data);
    *v = vector_init(v->element_size);
}

void *vector_take(vector_t *v) {
    void *data = v->data;
    *v = vector_init(v->element_size);
    return data;
}

void string_append(vector_t *v, const char *text, size_t length) {
    size_t used = v->count ? v->count - 1 : 0;
    assert(v->element_size == 1);
    xcheck(length <= SIZE_MAX - used - 1, "string size overflow");
    vector_reserve(v, used + length + 1);
    if (length) {
        memcpy((char *)v->data + used, text, length);
    }
    ((char *)v->data)[used + length] = '\0';
    v->count = used + length + 1;
}

void free_string_element(void *element) {
    free(*(char **)element);
}
