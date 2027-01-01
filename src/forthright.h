/* forthright.h - the interface for C programs that use the language.

   All state is in a VM.  A program may have several; each may be used by one
   thread at a time.  Functions that return int give 0 for success and -1 for
   failure unless their comment says otherwise. */
#ifndef FORTHRIGHT_H
#define FORTHRIGHT_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FORTHRIGHT_VERSION "1.0"

typedef struct VM VM;

/* A word written in C.  It takes its arguments from the stack and leaves its
   results there.  To fail, it returns the result of vm_error, or -1 after a
   function below has failed. */
typedef int (*VMFn)(VM *);

VM   *vm_new(void);
void  vm_free(VM *vm);

/* Add a word written in C.  "name" is visible everywhere, like a built-in word;
   "space:name" is a public word of that namespace. */
int   vm_register(VM *vm, const char *name, VMFn fn);

/* A pointer for the program's own use, for example inside its words. */
void  vm_set_data(VM *vm, void *data);
void *vm_get_data(const VM *vm);

/* ---- running code ----

   When one of these fails, the message is available from vm_message and
   vm_report, and the stack is empty.  The exception is a call made from inside
   a word written in C: the stack is then no use, but is not emptied, and the
   word should normally return -1 itself. */
int   vm_eval(VM *vm, const char *source);
int   vm_load(VM *vm, const char *path);    /* a whole source file */
int   vm_call(VM *vm, const char *name);    /* arguments are on the stack; the
                                               name may be "space:name" */

/* vm_eval accepts a definition in several pieces.  vm_pending is true while
   one is unfinished; vm_finish fails if one is. */
const char *vm_namespace(const VM *vm);         /* the current one */
int   vm_pending(const VM *vm);
int   vm_finish(VM *vm);
void  vm_set_file(VM *vm, const char *name);    /* for messages; line is 1 */

const char *vm_message(const VM *vm);
void  vm_report(const VM *vm, FILE *f);         /* message, place and trace */
int   vm_error(VM *vm, const char *fmt, ...);   /* always returns -1 */

/* ---- the stack ----

   Position 1 is the top.  Reading does not remove anything; use vm_drop. */
enum { VM_INT = 0, VM_FLOAT = 1, VM_NIL = 2, VM_WORD = 3, VM_STRING = 5, VM_ARRAY = 6 };

int   vm_depth(const VM *vm);                   /* returns the depth */
int   vm_type(const VM *vm, int pos);           /* returns -1 if too deep */
int   vm_drop(VM *vm, int n);

int   vm_get_int(VM *vm, int pos, int64_t *v);
int   vm_get_float(VM *vm, int pos, double *v);     /* accepts an integer */
/* NULL on failure.  Valid while the string is on the stack.  Followed by a
   zero byte, but may contain others; len may be NULL. */
const char *vm_get_string(VM *vm, int pos, size_t *len);

int   vm_push_int(VM *vm, int64_t v);
int   vm_push_float(VM *vm, double v);
int   vm_push_nil(VM *vm);
int   vm_push_string(VM *vm, const char *s, size_t len);    /* copies s */

int   vm_array_len(VM *vm, int pos, size_t *len);
int   vm_array_get(VM *vm, int pos, size_t index);  /* pushes the element */
int   vm_make_array(VM *vm, int n);                 /* from the top n values */

#ifdef __cplusplus
}
#endif
#endif
