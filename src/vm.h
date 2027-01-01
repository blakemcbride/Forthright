/* vm.h - types shared by the compiler and the inner interpreter. */
#ifndef VM_H
#define VM_H

#include "forthright.h"

/* ---- values ---------------------------------------------------------- */

/* T_INT must be 0: the interpreter tests two tags at once by or-ing them.
   Every tag from T_STR up is a reference-counted object. */
/* T_MARK is what [ leaves on the stack until ] collects the elements. */
enum { T_INT = 0, T_FLOAT, T_NIL, T_WORD, T_MARK, T_STR, T_ARR };

typedef struct Obj {
    size_t refs;
    int    is_array;            /* a Str or an Arr */
} Obj;

typedef struct {
    uint32_t tag;
    union {
        int64_t  i;
        double   f;
        uint32_t word;          /* index into VM.words */
        Obj     *obj;
    } u;
} Cell;

typedef struct {                /* never changed once made */
    Obj    h;
    size_t len;
    char   s[];                 /* followed by a zero byte */
} Str;

typedef struct Arr {
    Obj    h;
    size_t len, cap;
    Cell  *v;
    struct Arr *next;           /* while waiting to be freed */
    int    busy;                /* being printed */
} Arr;

#define MAX_LEN     ((size_t)1 << 28)   /* of a string or an array */
#define MAX_CELLS   (SIZE_MAX / sizeof(Cell) < MAX_LEN ? \
                     SIZE_MAX / sizeof(Cell) : MAX_LEN)     /* that fit in memory */

#define IS_OBJ(c)   ((c).tag >= T_STR)
#define RETAIN(c)   do { if (IS_OBJ(c)) (c).u.obj->refs++; } while (0)
#define RELEASE(c)  do { if (IS_OBJ(c) && --(c).u.obj->refs == 0) \
                             vm_obj_free((c).u.obj); } while (0)

void  vm_obj_free(Obj *o);
Cell  vm_cell_obj(Obj *o);         /* takes over the caller's reference */
int   vm_cell_true(Cell c);
Cell  vm_cell_int(int64_t i);
Cell  vm_cell_float(double f);
const char *vm_type_name(Cell c);

void *vm_xrealloc(void *p, size_t n);
char *vm_xstrdup(const char *s);

/* ---- instructions ---------------------------------------------------- */

/* Binary operators.  The first three do arithmetic; the rest compare. */
enum { B_ADD, B_SUB, B_MUL, B_LT, B_GT, B_LE, B_GE, B_EQ, B_NE, B_COUNT };
#define B_ARITH 3               /* number of arithmetic operators */

/* Where a binary operator finds its operands: Stack, Local, Immediate. */
enum { M_SS, M_SL, M_SI, M_LL, M_LI, M_COUNT };

/* Three families of merged instructions, then the plain ones:
     OP_BIN    operands                push the result
     OP_JUMPN  operands, offset        compare; jump if false
     OP_BINST  operands, local         arithmetic; store the result in a local
   Jump offsets are relative to the instruction that follows. */
#define OP_BIN(op, m)    ((op) * M_COUNT + (m))
#define OP_JUMPN(op, m)  (B_COUNT * M_COUNT + ((op) - B_ARITH) * M_COUNT + (m))
#define OP_BINST(op, m)  ((2 * B_COUNT - B_ARITH) * M_COUNT + (op) * M_COUNT + (m))

enum {
    OP_INT = 2 * B_COUNT * M_COUNT,     /* imm32 */
    OP_INT64,                   /* two words */
    OP_FLOAT,                   /* two words */
    OP_WORDREF,                 /* word */
    OP_NIL,
    OP_LOCAL,                   /* local */
    OP_STORE,                   /* local */
    OP_CALL,                    /* word */
    OP_PRIM,                    /* word */
    OP_EXECUTE,
    OP_RET,
    OP_JUMP,                    /* offset */
    OP_JZ,                      /* offset */
    OP_FOR,                     /* local, offset */
    OP_NEXT,                    /* local, offset */
    OP_DUP, OP_DROP, OP_SWAP, OP_OVER, OP_ROT,
    OP_DIV, OP_MOD,
    OP_CONST,                   /* index into the word's constants */
    OP_GLOBAL,                  /* word */
    OP_GSTORE,                  /* word */
    OP_MARK, OP_GATHER, OP_AT, OP_PUT,
    OP_DEFERRED,                /* word: run what it is set to */
    OP_DSTORE,                  /* word: set it */
    OP_COMPILE,                 /* word: compile it */
    OP_SYNTAX                   /* number: act as if, for, -> and so on */
};

/* ---- words ----------------------------------------------------------- */

typedef struct {
    char     *name;
    char     *full;             /* with the namespace, for messages */
    uint32_t  ns;               /* namespace */
    int       is_public;
    VMFn      prim;             /* NULL for a compiled word */
    int       op;               /* instruction to emit in line, or -1 */
    uint32_t *code;
    size_t    ncode;
    const char *file;           /* where it was defined; NULL if built in */
    struct Line { uint32_t at, line; } *lines;  /* line of the code from "at" on */
    size_t    nlines, linecap;
    size_t    room;             /* most cells the body can push by itself */
    uint32_t  nparams;
    uint32_t  nlocals;          /* parameters included */
    int       nresults;         /* -1 when not declared */
    Cell     *consts;           /* string literals */
    size_t    nconsts;
    int       is_var;
    int       is_deferred;
    int       immediate;        /* runs while its user is being compiled */
    int       erased;           /* no longer has a name, but may be in use */
    int       took_stack;       /* its definition used values from the stack */
    char     *text;             /* source, from the colon to the semicolon */
    char     *doc;              /* the comments made with \\, or NULL */
    size_t    doc_inside;       /* how much of doc is also in the text */
    Cell      value;            /* of a global, or what a deferred word does */
} Word;

typedef struct {
    const uint32_t *ip;
    const Word     *word;
    Cell           *lp;
    Cell           *dbase;      /* data stack after parameters were taken */
} Frame;

typedef struct {
    char *name;
    int   gone;                 /* erased: unknown until it is used again */
} Space;

typedef struct Buf {
    char  *s;
    size_t len, cap;
} Buf;

/* ---- compiler state --------------------------------------------------- */

typedef struct {
    int    kind;
    size_t addr;
    int    slot;
    size_t nnames;
} Ctl;

typedef struct {
    char *name;                 /* NULL for a hidden slot */
} LocalName;

typedef struct {
    Word      *word;            /* being compiled */
    const int *line;            /* the VM's current line */
    int        in_def;          /* a definition, not a line at the prompt */
    int        in_comment;
    int        want;            /* what the next token must be */
    size_t     codecap;
    size_t    *starts;          /* where each instruction begins */
    size_t     nstarts, startcap;
    size_t     barrier;         /* no merging of code before this */
    Ctl       *ctl;
    size_t     nctl, ctlcap;
    LocalName *names;           /* index is the slot number */
    size_t     nnames, namecap;
    Word      *text_of;         /* whose source is being kept, or NULL */
    Buf        text;            /* what has been kept so far */
    const char *from;           /* where the rest of it starts */
    int        level;           /* the call of scan that is reading it */
    int        depth;           /* of the data stack at the colon */
} Compiler;

/* ---- the machine ------------------------------------------------------ */

#define DATA_CELLS   65536
#define LOCAL_CELLS  262144
#define FRAMES       65536
#define SLACK        300        /* cells that may be pushed unchecked */
#define MAX_NESTED   100        /* C calls back into the interpreter */
#define MAX_RESULTS  255        /* must be less than SLACK */

struct VM {
    Cell   *stack, *sp, *slimit;
    Cell   *locals, *ltop, *llimit;
    Frame  *frames, *fp, *flimit;

    Space  *spaces;             /* the namespaces */
    uint32_t nspaces;
    uint32_t ns;                /* the current one */
    Word  **words;              /* NULL where an erased word was freed */
    size_t  nwords, wordcap;
    uint32_t *hash;             /* word index + 1, or 0 */
    size_t  hashcap;

    Compiler c;
    const char *file;           /* being compiled */
    int     line;
    char  **files;              /* every file name used so far */
    size_t  nfiles;

    const Word *catcher;        /* the word catch */
    char    err[256];           /* message of the last error */
    Cell    thrown;             /* what throw was given; nil for other errors */
    const char *errfile;
    int     errline;            /* 0 until known */
    Buf    *trace;

    int     scans;              /* calls of scan in progress */
    const char *src;            /* rest of the text being compiled, or NULL */
    Word   *last;               /* most recent definition, or NULL */
    int     nested;             /* calls of vm_run, and of words in C by vm_call,
                                   in progress; 0 if nothing is running */
    uint64_t random;            /* state of the generator */
    void   *data;               /* belongs to the program using the VM */
};

int   vm_need(VM *vm, const char *name, int n); /* n cells on the stack? */

typedef struct {
    const char *name;
    VMFn        fn;
} Prim;

/* data.c */
/* In a primitive: the nth cell from the top, and what it refers to. */
#define TOP(n)  (vm->sp[-(n)])
#define STR(c)  ((Str *)(c).u.obj)
#define ARR(c)  ((Arr *)(c).u.obj)

int  vm_wrong(VM *vm, const char *name, Cell c);        /* a type error */
int  vm_result(VM *vm, int n, Cell c);  /* replace the top n cells by c */
int  vm_result_text(VM *vm, int n, const char *t, size_t len);
int  vm_arr_push(VM *vm, Arr *a, Cell x);

/* text.c, files.c, and lib.fr turned into a C array */
extern const Prim vm_text_prims[], vm_file_prims[];
extern const char vm_lib_source[];
Str *vm_read_file(VM *vm, const char *name);
int  vm_write_file(VM *vm, const char *name, const char *mode, const char *s, size_t n);
const char *vm_file_name(VM *vm, int pos);      /* on the stack, or NULL */

extern const Prim vm_data_prims[];         /* ends with a NULL name */
Str *vm_str_new(VM *vm, size_t n);
Arr *vm_arr_new(VM *vm, size_t n);
int  vm_str_compare(const Str *a, const Str *b);
void vm_plain_point(char *t);       /* a number: undo what the locale did */
void vm_buf_add(Buf *b, const char *s, size_t n);
void vm_buf_text(Buf *b, const char *s);
void vm_buf_cell(Buf *b, const VM *vm, Cell c, int depth);
int  vm_seq_at(VM *vm, Cell seq, Cell idx, Cell *r);
int  vm_arr_put(VM *vm, Cell value, Cell arr, Cell idx);
int  vm_arr_gather(VM *vm);

/* The first two namespaces.  Words in NS_BUILTIN are visible everywhere. */
enum { NS_BUILTIN, NS_MAIN };

/* dict.c */
uint32_t vm_dict_append(VM *vm, Word *w);      /* store, but do not name yet */
void     vm_dict_publish(VM *vm, uint32_t index);
int      vm_dict_find(const VM *vm, uint32_t ns, const char *name);  /* or -1 */
Word    *vm_word_new(const VM *vm, uint32_t ns, const char *name);
int      vm_space_find(const VM *vm, const char *name, size_t len);  /* or -1 */
uint32_t vm_space_open(VM *vm, const char *name, size_t len);   /* find or make */
uint32_t vm_space_slot(VM *vm, const char *name, size_t len);   /* the same, but
                                                a new or erased one stays unknown */
void     vm_dict_forget(VM *vm);                /* drop the names of erased words */
void     vm_word_free(Word *w);

/* run.c */
int   vm_run(VM *vm, const Word *w);        /* a compiled word */
int   vm_run_word(VM *vm, const Word *w);   /* any word */
int   vm_equal(Cell a, Cell b);
int   vm_less(Cell a, Cell b);      /* two numbers or two strings */

/* compile.c */
int   vm_parse_number(const char *t, Cell *v);
int   vm_is_space(char ch);
int   vm_lookup(VM *vm, const char *t);
int   vm_check_name(VM *vm, const char *t);
int   vm_compile_word(VM *vm, uint32_t i);
int   vm_compile_syntax(VM *vm, uint32_t i);
extern const Prim vm_compile_prims[];
void  vm_compiler_init(VM *vm);
void  vm_compiler_free(VM *vm);

int   vm_syntax_count(void);

/* space.c */
typedef struct {                /* everything that can be reached from some start */
    VM          *vm;
    int          follow;        /* go on into the words that are found? */
    unsigned char *word;        /* for each word: was it found? */
    uint32_t    *words;         /* those found, in the order found */
    size_t       nwords, donewords;
    Obj        **objs;          /* likewise the strings and arrays */
    size_t       nobjs, doneobjs, objcap;
    uint32_t    *hash;          /* index into objs + 1, or 0 */
    size_t       hashcap;
} Reach;
void     vm_reach_init(Reach *r, VM *vm, int follow);
void     vm_reach_word(Reach *r, uint32_t i);
void     vm_reach_cell(Reach *r, Cell c);
void     vm_reach_run(Reach *r);
uint32_t vm_reach_obj(Reach *r, const Obj *o);  /* its number; it must be there */
void     vm_reach_free(Reach *r);

int   vm_op_args(uint32_t op);          /* number of operands, or -1 */
int   vm_op_has_word(uint32_t op);      /* is the operand a word? */
void  vm_space_needed(VM *vm, uint32_t ns, unsigned char *keep);
void  vm_space_unname(VM *vm, uint32_t ns);
void  vm_space_sweep(VM *vm);
int   vm_space_busy(VM *vm, const char *what);  /* error if compiling */
extern const Prim vm_space_prims[], vm_image_prims[];

/* The first line of a file made by save-namespace, around the name. */
#define SAVED_BEFORE "\\ The namespace "
#define SAVED_AFTER  ", written by save-namespace."
size_t vm_image_spaces(const char *b, size_t n, const char **name, size_t *len, size_t at);

/* dir.c */
int   vm_path_exists(const char *path);
extern const Prim vm_dir_prims[];

/* doc.c */
int   vm_doc_line(VM *vm);
extern const Prim vm_doc_prims[];

/* prims.c */
const char *vm_file_intern(VM *vm, const char *name);
void  vm_prims_install(VM *vm);

#endif
