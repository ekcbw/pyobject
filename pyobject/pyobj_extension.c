#include <stdint.h>
#include <patchlevel.h>   // PY_MAJOR_VERSION / PY_MINOR_VERSION

#if defined(_MSC_VER) && _MSC_VER < 1910
/* VS2015 及更早 */
#  include <emmintrin.h>
#  define _mm_loadu_si64(ptr) _mm_loadl_epi64((__m128i const *)(ptr))
#endif

#if PY_MINOR_VERSION >= 12
#  if defined(_WIN32)
#    define PYOBJ_HAVE_INTERNAL_HEADERS 1
#  elif defined(__has_include)
#    if __has_include(<internal/pycore_object.h>) && __has_include(<internal/pycore_typeobject.h>)
#      define PYOBJ_HAVE_INTERNAL_HEADERS 1
#    endif
#  endif
#endif

#if defined(PYOBJ_HAVE_INTERNAL_HEADERS) && !defined(_WIN32) && PY_MINOR_VERSION == 12
#define Py_BUILD_CORE
#define PYOBJ_EARLY_BUILD_CORE 1
#endif

#include <Python.h>

#ifdef PYOBJ_HAVE_INTERNAL_HEADERS
#ifndef PYOBJ_EARLY_BUILD_CORE
#define Py_BUILD_CORE
#endif
#define Py_BUILD_CORE_MODULE
#include <internal/pycore_object.h>        // _PyType_HasFeature()
#include <internal/pycore_typeobject.h>    // struct type_cache
#undef Py_BUILD_CORE_MODULE
#undef Py_BUILD_CORE
#endif
#undef PYOBJ_EARLY_BUILD_CORE

PyDoc_STRVAR(convptr_doc, u8"convptr(pointer) -> object"
    u8"\n"
    u8"Convert a integer pointer to a Python object, as a reverse of id()."
    u8"Warning:Converting an invalid pointer may lead to crashes.");
PyDoc_STRVAR(py_inc_doc, u8"py_incref(obj)"
    u8"\n"
    u8"Increase the reference count of an object."
    u8"Warning:Improper use of this function may lead to crashes.");
PyDoc_STRVAR(py_dec_doc, u8"py_decref(obj)"
    u8"\n"
    u8"Decrease the reference count of an object."
    u8"Warning:Improper use of this function may lead to crashes.");
PyDoc_STRVAR(getrealref_doc, u8"getrealrefcount(obj) -> int"
    u8"\n"
    u8"Get the actual reference count of an object before calling getrealrefcount(). Unlike "
    u8"sys.getrefcount(), this function ignores the reference count increase when called.\n");
PyDoc_STRVAR(setref_doc, u8"setrefcount(obj, n: int)"
    u8"\n"
    u8"Set the actual reference count of an object before calling setrefcount() to n, "
    u8"as a reverse of getrealrefcount(), ignoring the reference count increase when called.\n"
    u8"Warning: Improper use of this function may lead to crashes.");
PyDoc_STRVAR(list_in_doc, u8"list_in(obj, lst)"
    u8"\n"
    u8"Determine whether `obj` is in the sequence `lst`.\nCompared to the built-in "
    u8"Python call `obj in lst` that invokes the `==` operator (__eq__) multiple times, "
    u8"this function directly compares the pointers to improve efficiency.");
PyDoc_STRVAR(getrefcount_nogil_doc, u8"getrefcount_nogil(obj) -> tuple[int, int]\n"
    u8"Get the reference counts in GIL-free versions of Python 3.13+, returning a tuple of "
    u8"(ob_ref_local, ob_ref_shared), ignoring the reference count increase when called.");
PyDoc_STRVAR(setrefcount_nogil_doc, u8"setrefcount_nogil(obj, ref_data: tuple[int, int])\n"
    u8"Set the reference counts in GIL-free versions of Python 3.13+, with ref_data being a tuple of "
    u8"(ob_ref_local, ob_ref_shared), ignoring the reference count increase when called.\n"
    u8"Warning: Improper use of this function may lead to crashes.");
PyDoc_STRVAR(get_string_intern_doc, u8"get_string_intern_dict() -> dict[str, str]\n"
    u8"Return the internal dictionary for interning strings (sys.intern()).");
PyDoc_STRVAR(redirect_function_doc, u8"redirect_function(callable, wrapper) -> restore.\n"
    u8"Redirect calls to callable to wrapper. Calls to callable made inside wrapper reach the original.");

#if PY_MAJOR_VERSION < 3
#error "Python 3 is required"
#endif

#if PY_MINOR_VERSION >= 13
#define _PY313PLUS
#if defined(Py_GIL_DISABLED)
// _PY313PLUS_NO_GIL: 是否启用无GIL的引用计数
#define _PY313PLUS_NO_GIL
#endif

// 兼容旧版本Python
#elif PY_MINOR_VERSION <= 12
#define Py_mod_gil 0
#define Py_MOD_GIL_NOT_USED NULL

#if PY_MINOR_VERSION <= 11
#define Py_mod_multiple_interpreters 0
#define Py_MOD_PER_INTERPRETER_GIL_SUPPORTED NULL
#else
#define _PY312
#endif

#endif

#if PY_MINOR_VERSION >= 12
#define _PY312PLUS /* 3.12+所有版本 */
#endif

/* 缺少 internal 头文件时禁用 3.12+ 内部特性 */
#ifndef PYOBJ_HAVE_INTERNAL_HEADERS
#ifdef _PY312
#undef _PY312
#endif
#ifdef _PY312PLUS
#undef _PY312PLUS
#endif
#endif

#if PY_MINOR_VERSION < 8
typedef PyObject *(*vectorcallfunc)(PyObject *callable, PyObject *const *args,
                                    size_t nargsf, PyObject *kwnames);
#endif

#define PYOBJ_MAX_REDIRECTS 64
#define PYOBJ_MAX_TCALL_PATCHES 32

typedef enum { PYOBJ_REDIRECT_VCALL = 1, PYOBJ_REDIRECT_TCALL = 2 } pyobj_redirect_kind;

typedef struct {
    int active;
    int nesting;        /* 正在执行wrapper时的嵌套层数，此时调用目标callable直接调用原函数 */
    unsigned long gen;
    pyobj_redirect_kind kind;
    PyObject *target;   /* 强引用，保留到槽位被复用为止 */
    PyObject *wrapper;  /* 强引用 */
    vectorcallfunc orig_vcall;
    vectorcallfunc *vcall_slot;
    int tcall_patch;    /* pyobj_tcall_patches下标，-1表示无 */
} pyobj_redirect_entry;

typedef struct {
    PyTypeObject *tp;
    ternaryfunc orig_call;
    int refcount;
} pyobj_tcall_patch;

typedef struct {
    int id;
    unsigned long gen;
} pyobj_redirect_handle;

static pyobj_redirect_entry pyobj_redirects[PYOBJ_MAX_REDIRECTS];
static pyobj_tcall_patch pyobj_tcall_patches[PYOBJ_MAX_TCALL_PATCHES];
static const char *PYOBJ_HANDLE_CAPSULE = "pyobj_extension.redirect_handle";

static const int REFCNT_DELTA=2; // 调用时新增的引用计数
PyObject *convptr(PyObject *self, PyObject *args) {
    PyObject *obj = NULL;
    size_t num = 0;
    if (!PyArg_ParseTuple(args,((sizeof(void*)==8)?"K":"k"), &num)) { // 兼容32和64位
        return NULL;
    }

    obj = (PyObject*)num; // 获取指针对应的Python对象
    Py_INCREF(obj);
    return obj;
}
PyObject *py_incref(PyObject *self, PyObject *args) {
    PyObject *obj = NULL;
    if (!PyArg_ParseTuple(args, "O", &obj)) {
        return NULL;
    }

    Py_INCREF(obj);
    Py_RETURN_NONE;
}
PyObject *py_decref(PyObject *self, PyObject *args) {
    PyObject *obj = NULL;
    if (!PyArg_ParseTuple(args, "O", &obj)) {
        return NULL;
    }

    Py_DECREF(obj);
    Py_RETURN_NONE;
}

PyObject *getrealrefcount(PyObject *self, PyObject *args) {
#ifdef _PY313PLUS_NO_GIL
    PyErr_SetString(PyExc_RuntimeError, "getrealrefcount is not available in GIL-free versions of Python 3.13+");
    return NULL;
#else
    PyObject *obj;
    if (!PyArg_ParseTuple(args,"O",&obj)){
        return NULL;
    }
    return PyLong_FromSsize_t(obj->ob_refcnt-REFCNT_DELTA);
#endif
}
PyObject *setrefcount(PyObject *self, PyObject *args, PyObject *kwargs) {
#ifdef _PY313PLUS_NO_GIL
    PyErr_SetString(PyExc_RuntimeError, "setrefcount is not available in GIL-free versions of Python 3.13+");
    return NULL;
#else
    PyObject *obj;Py_ssize_t n;
    static char *keywords[]={"obj","n",NULL};
    if (!PyArg_ParseTupleAndKeywords(args,kwargs,"On",keywords,&obj,&n)){
        return NULL;
    }
    obj->ob_refcnt=n+REFCNT_DELTA; // 设置新引用计数
    Py_RETURN_NONE;
#endif
}
PyObject *getrefcount_nogil(PyObject *self, PyObject *args){
#ifndef _PY313PLUS_NO_GIL
    PyErr_SetString(PyExc_RuntimeError, "getrefcount_nogil is only available in GIL-free versions of Python 3.13+");
    return NULL;
#else
    PyObject *obj;
    if (!PyArg_ParseTuple(args,"O",&obj)){
        return NULL;
    }
    PyObject *result = PyTuple_New(2);
    PyTuple_SetItem(result, 0, PyLong_FromUnsignedLong(obj->ob_ref_local-REFCNT_DELTA));
    PyTuple_SetItem(result, 1, PyLong_FromSize_t(obj->ob_ref_shared));
    return result;
#endif
}
PyObject *setrefcount_nogil(PyObject *self, PyObject *args, PyObject *kwargs){
#ifndef _PY313PLUS_NO_GIL
    PyErr_SetString(PyExc_RuntimeError, "setrefcount_nogil is only available in GIL-free versions of Python 3.13+");
    return NULL;
#else
    PyObject *obj = NULL;
    PyObject *ref_data = NULL;
    static char *kwlist[] = {"obj", "ref_data", NULL};
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &obj, &ref_data)) {
        return NULL;
    }
    if (!PyTuple_Check(ref_data) || PyTuple_Size(ref_data) != 2) {
        PyErr_SetString(PyExc_TypeError, "ref_data must be a tuple of (ob_ref_local, ob_ref_shared)");
        return NULL;
    }
    PyObject *ob_ref_local_obj = PyTuple_GetItem(ref_data, 0);
    PyObject *ob_ref_shared_obj = PyTuple_GetItem(ref_data, 1);

    uint32_t ob_ref_local = PyLong_AsUnsignedLong(ob_ref_local_obj)+REFCNT_DELTA;
    if (PyErr_Occurred()) return NULL;
    size_t ob_ref_shared = PyLong_AsSize_t(ob_ref_shared_obj);
    if (PyErr_Occurred()) return NULL;

    PyGILState_STATE gstate = PyGILState_Ensure();
    obj->ob_ref_local=ob_ref_local; // 设置新引用计数
    obj->ob_ref_shared=ob_ref_shared;
    PyGILState_Release(gstate);

    Py_RETURN_NONE;
#endif
}

PyObject *list_in(PyObject *self, PyObject *args, PyObject *kwargs) {
    PyObject *obj, *lst_obj;
    // 解析输入参数，参数为待查找对象和一个序列(列表或元组)
    static char *keywords[] = {"obj", "lst", NULL};
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", keywords, &obj, &lst_obj)) {
        return NULL;
    }
    PyObject *lst = PySequence_Fast(lst_obj, "expect a sequence");
    Py_ssize_t n = PySequence_Fast_GET_SIZE(lst);
    PyObject *item;

    for (Py_ssize_t i = 0; i < n; ++i) {
        item = PySequence_Fast_GET_ITEM(lst, i);  // 获取索引i的元素
        if (obj == item) {
            Py_DECREF(lst);
            Py_RETURN_TRUE;
        }
    }

    Py_DECREF(lst);
    Py_RETURN_FALSE;
}
PyObject *_list_setnull(PyObject *self, PyObject *args) {
    PyObject *list; Py_ssize_t index;
    if (!PyArg_ParseTuple(args, "On", &list, &index)) return NULL;
    if (!PyList_Check(list)) {
        PyErr_SetString(PyExc_TypeError, "expected a list");
        return NULL;
    }

    if(PyList_SetItem(list, index, NULL) < 0) return NULL;
    Py_RETURN_NONE;
}

static PyObject* get_type_flag(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", NULL};
    PyObject *typeobj;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O", kwlist, &typeobj))
        return NULL;

    PyTypeObject *type = (PyTypeObject *)typeobj;
    unsigned long flags = type->tp_flags;
    return PyLong_FromUnsignedLong(flags);
}
static PyObject* set_type_flag(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "flag", NULL};
    PyObject *typeobj, *flag;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &flag))
        return NULL;

    unsigned long new_flag = PyLong_AsUnsignedLong(flag);
    PyTypeObject *type = (PyTypeObject *)typeobj;
    type->tp_flags = new_flag;
    Py_RETURN_NONE;
}

static PyObject* set_type_base(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "base", NULL};
    PyObject *typeobj, *base;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &base))
        return NULL;

    Py_INCREF(base);
    PyTypeObject *type = (PyTypeObject *)typeobj;
    type->tp_base = (PyTypeObject *)base;
    Py_RETURN_NONE;
}
static PyObject* set_type_bases(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "bases", NULL};
    PyObject *typeobj, *bases;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &bases))
        return NULL;

    Py_INCREF(bases);
    PyTypeObject *type = (PyTypeObject *)typeobj;
    type->tp_bases = bases;
    Py_RETURN_NONE;
}
static PyObject* set_type_mro(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "mro", NULL};
    PyObject *typeobj, *mro;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &mro))
        return NULL;

    Py_INCREF(mro);
    PyTypeObject *type = (PyTypeObject *)typeobj;
    type->tp_mro = mro;
    Py_RETURN_NONE;
}

static PyObject* get_string_intern_dict(PyObject *self, PyObject *args) {
    #ifndef _Py_INTERP_CACHED_OBJECT
    PyErr_SetString(PyExc_NotImplementedError, "CPython 3.12+ is required");
    return NULL;
    #else
    PyInterpreterState *interp = _PyInterpreterState_GET();
    PyObject *result = _Py_INTERP_CACHED_OBJECT(interp, interned_strings);
    Py_INCREF(result);
    return result;
    #endif
}

#ifdef _PY312
#define managed_static_type_state static_builtin_state /* 兼容3.12 */
#endif

#ifdef _PY312PLUS
static managed_static_type_state *
pyobj_static_type_state(PyInterpreterState *interp, PyTypeObject *self)
{
    size_t raw = (size_t)self->tp_subclasses;
    if (raw == 0) {
        return NULL; /* 未初始化 */
    }
    size_t index = raw - 1;
#ifdef _PY312
    if (index < _Py_MAX_STATIC_BUILTIN_TYPES) {
        static_builtin_state *state = &interp->types.builtins[index];
        if (state->type == self) {
            return state;
        }
    }
#else
    if (index < _Py_MAX_MANAGED_STATIC_BUILTIN_TYPES) {
        managed_static_type_state *state =
            &interp->types.builtins.initialized[index];
        if (state->type == self) {
            return state;
        }
    }
    if (index < _Py_MAX_MANAGED_STATIC_EXT_TYPES) {
        managed_static_type_state *state =
            &interp->types.for_extensions.initialized[index];
        if (state->type == self) {
            return state;
        }
    }
#endif
    return NULL;
}
#endif

PyObject **_lookup_tp_subclasses(PyTypeObject *self){ // 来自解释器的实现typeobject.c
    #ifdef _PY312PLUS
    if (self->tp_flags & _Py_TPFLAGS_STATIC_BUILTIN) {
        PyInterpreterState *interp = _PyInterpreterState_GET();
        managed_static_type_state *state = pyobj_static_type_state(interp, self);
        if (state == NULL) {
            return NULL;
        }
        return &(state->tp_subclasses);
    }
    #elif PY_MINOR_VERSION >= 12
    if (!(self->tp_flags & Py_TPFLAGS_HEAPTYPE)) {
        return NULL;
    }
    #endif
    return (PyObject **)&(self->tp_subclasses);
}
static PyObject* get_type_subclasses(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", NULL};
    PyObject *typeobj;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O", kwlist, &typeobj))
        return NULL;

    PyTypeObject *type = (PyTypeObject *)typeobj;
    PyObject **slot = _lookup_tp_subclasses(type);
    if (slot == NULL) {
        PyErr_SetString(PyExc_NotImplementedError,
            "get_type_subclasses() cannot access static type state in this build");
        return NULL;
    }
    PyObject *subclasses = *slot;
    if(!subclasses) Py_RETURN_NONE;
    Py_INCREF(subclasses); // 返回新引用，避免调用方释放后tp_subclasses悬空
    return subclasses;
}

static PyObject* set_type_subclasses(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "subclasses", NULL};
    PyObject *typeobj, *subclasses;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &subclasses))
        return NULL;

    PyTypeObject *type = (PyTypeObject *)typeobj;
    PyObject **slot = _lookup_tp_subclasses(type);
    if (slot == NULL) {
        PyErr_SetString(PyExc_NotImplementedError,
            "set_type_subclasses() cannot access static type state in this build");
        return NULL;
    }
    PyObject *old = *slot;
    if (PyLong_Check(subclasses) && PyLong_AsLong(subclasses) == 0) {
        *slot = NULL; // 传入0表示设为NULL
        Py_XDECREF(old);
    } else {
        Py_INCREF(subclasses); // 先增加新引用，再减少旧引用，避免新旧对象相同时被提前释放
        *slot = subclasses;
        Py_XDECREF(old);
    }
    Py_RETURN_NONE;
}
static PyObject* set_type_subclasses_by_cls(PyObject *self, PyObject *args, PyObject *kwargs) {
    static char *kwlist[] = {"typeobj", "cls", NULL};
    PyObject *typeobj, *cls;

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO", kwlist, &typeobj, &cls))
        return NULL;

    PyTypeObject *dst = (PyTypeObject *)typeobj, *src = (PyTypeObject *)cls;
    PyObject **dst_slot = _lookup_tp_subclasses(dst);
    PyObject **src_slot = _lookup_tp_subclasses(src);
    if (dst_slot == NULL || src_slot == NULL) {
        PyErr_SetString(PyExc_NotImplementedError,
            "set_type_subclasses_by_cls() cannot access static type state in this build");
        return NULL;
    }
    PyObject *new_subclasses = *src_slot;
    Py_XINCREF(new_subclasses);
    PyObject *old = *dst_slot;
    *dst_slot = new_subclasses;
    Py_XDECREF(old);
    Py_RETURN_NONE;
}

#if PY_MINOR_VERSION >= 9
#if PY_MINOR_VERSION < 11
#include <frameobject.h> /* 3.9/3.10 的 PyFrame_GetBack 声明在 cpython/frameobject.h */
#endif
static PyObject *pyobj_redirect_vectorcall(PyObject *callable, PyObject *const *args,
                                         size_t nargsf, PyObject *kwnames);

static pyobj_tcall_patch *
pyobj_find_tcall_patch(PyTypeObject *tp)
{
    for (int i = 0; i < PYOBJ_MAX_TCALL_PATCHES; i++) {
        if (pyobj_tcall_patches[i].tp == tp && pyobj_tcall_patches[i].refcount > 0)
            return &pyobj_tcall_patches[i];
    }
    return NULL;
}

static ternaryfunc
pyobj_find_orig_tcall(PyTypeObject *tp)
{
    for (int i = 0; i < PYOBJ_MAX_TCALL_PATCHES; i++) {
        if (pyobj_tcall_patches[i].tp == tp && pyobj_tcall_patches[i].orig_call != NULL)
            return pyobj_tcall_patches[i].orig_call;
    }
    return NULL;
}

/* wrapper是否已在当前调用栈中: 用户直接调用wrapper时, 其中的目标函数调用也应直达原函数 */
static int
pyobj_wrapper_active(PyObject *wrapper)
{
    PyCodeObject *code = NULL;
    if (wrapper == NULL) return 0;
    if (PyFunction_Check(wrapper))
        code = (PyCodeObject *)PyFunction_GET_CODE(wrapper);
    else if (PyMethod_Check(wrapper) && PyFunction_Check(PyMethod_GET_FUNCTION(wrapper)))
        code = (PyCodeObject *)PyFunction_GET_CODE(PyMethod_GET_FUNCTION(wrapper));
    if (code == NULL) return 0; /* 非Python函数(如内建函数)无法判断, 依赖nesting计数 */
    PyFrameObject *frame = PyEval_GetFrame();
    Py_XINCREF(frame);
    int found = 0;
    while (frame != NULL) {
        PyCodeObject *fc = PyFrame_GetCode(frame);
        if (fc == code) {
            Py_XDECREF(fc);
            found = 1;
            break;
        }
        Py_XDECREF(fc);
        PyFrameObject *back = PyFrame_GetBack(frame);
        Py_DECREF(frame);
        frame = back;
    }
    Py_XDECREF(frame);
    return found;
}

static PyObject *
pyobj_redirect_tcall(PyObject *callable, PyObject *args, PyObject *kwargs)
{
    for (int i = 0; i < PYOBJ_MAX_REDIRECTS; i++) {
        pyobj_redirect_entry *e = &pyobj_redirects[i];
        if (e->active && e->kind == PYOBJ_REDIRECT_TCALL && e->target == callable) {
            if (e->nesting || pyobj_wrapper_active(e->wrapper)) break; /* wrapper中调用目标函数时直接调用原函数 */
            unsigned long gen = e->gen;
            PyObject *res;
            e->nesting++;
            if (args != NULL)
                res = PyObject_Call(e->wrapper, args, kwargs);
            else {
                PyObject *empty = PyTuple_New(0);
                if (empty == NULL) {
                    if (e->gen == gen) e->nesting--;
                    return NULL;
                }
                res = PyObject_Call(e->wrapper, empty, kwargs);
                Py_DECREF(empty);
            }
            if (e->gen == gen) e->nesting--; /* wrapper中可能重新hook，此时槽位已被重置 */
            return res;
        }
    }
    ternaryfunc orig = pyobj_find_orig_tcall(Py_TYPE(callable));
    if (orig == NULL) {
        PyErr_SetString(PyExc_RuntimeError, "pyobj_extension redirect: no original tp_call found");
        return NULL;
    }
    return orig(callable, args, kwargs);
}

static PyObject *
pyobj_redirect_vectorcall(PyObject *callable, PyObject *const *args,
                        size_t nargsf, PyObject *kwnames)
{
    size_t nargs = PyVectorcall_NARGS(nargsf);
    for (int i = 0; i < PYOBJ_MAX_REDIRECTS; i++) {
        pyobj_redirect_entry *e = &pyobj_redirects[i];
        if (e->active && e->kind == PYOBJ_REDIRECT_VCALL && e->target == callable) {
            if (e->nesting || pyobj_wrapper_active(e->wrapper)) /* wrapper中调用目标函数时直接调用原函数 */
                return e->orig_vcall(callable, args, nargsf, kwnames);
            unsigned long gen = e->gen;
            e->nesting++;
            PyObject *res = PyObject_Vectorcall(e->wrapper, args, nargs, kwnames);
            if (e->gen == gen) e->nesting--;
            return res;
        }
    }
    PyErr_SetString(PyExc_RuntimeError, "pyobj_extension redirect: no original vectorcall found");
    return NULL;
}

static void
pyobj_redirect_deactivate(pyobj_redirect_entry *e)
{
    if (!e->active) return;
    e->active = 0;
    if (e->kind == PYOBJ_REDIRECT_VCALL) {
        if (e->vcall_slot != NULL && *e->vcall_slot == pyobj_redirect_vectorcall)
            *e->vcall_slot = e->orig_vcall;
        e->vcall_slot = NULL;
    } else if (e->kind == PYOBJ_REDIRECT_TCALL && e->tcall_patch >= 0) {
        pyobj_tcall_patch *p = &pyobj_tcall_patches[e->tcall_patch];
        p->refcount--;
        if (p->refcount <= 0) {
            if (p->tp != NULL && p->tp->tp_call == (ternaryfunc)pyobj_redirect_tcall)
                p->tp->tp_call = p->orig_call;
            p->refcount = 0;
        }
    }
    Py_CLEAR(e->wrapper);
}

static void
pyobj_redirect_capsule_free(PyObject *capsule)
{
    pyobj_redirect_handle *h = PyCapsule_GetPointer(capsule, PYOBJ_HANDLE_CAPSULE);
    if (h != NULL) PyMem_Free(h);
    PyErr_Clear();
}

static pyobj_redirect_handle *
pyobj_redirect_get_handle(PyObject *capsule)
{
    return (pyobj_redirect_handle *)PyCapsule_GetPointer(capsule, PYOBJ_HANDLE_CAPSULE);
}

static PyObject *
pyobj_redirect_restore_call(PyObject *self, PyObject *ignored)
{
    pyobj_redirect_handle *h = pyobj_redirect_get_handle(self);
    if (h == NULL) return NULL;
    if (h->id >= 0 && h->id < PYOBJ_MAX_REDIRECTS) {
        pyobj_redirect_entry *e = &pyobj_redirects[h->id];
        if (e->active && e->gen == h->gen)
            pyobj_redirect_deactivate(e);
    }
    Py_RETURN_NONE;
}

static PyMethodDef pyobj_redirect_restore_def = {
    "restore", (PyCFunction)pyobj_redirect_restore_call, METH_NOARGS, "Remove the redirect."};

static PyObject *
redirect_function(PyObject *self, PyObject *args)
{
    PyObject *target, *wrapper;
    if (!PyArg_ParseTuple(args, "OO", &target, &wrapper)) return NULL;
    if (!PyCallable_Check(target) || !PyCallable_Check(wrapper)) {
        PyErr_SetString(PyExc_TypeError, "Arguments of redirect_function() must be callables");
        return NULL;
    }
    for (int i = 0; i < PYOBJ_MAX_REDIRECTS; i++) { /* 同一目标只保留一个活动hook */
        if (pyobj_redirects[i].active && pyobj_redirects[i].target == target)
            pyobj_redirect_deactivate(&pyobj_redirects[i]);
    }
    PyTypeObject *target_type = Py_TYPE(target);
    vectorcallfunc orig_vcall = NULL;
    vectorcallfunc *slot = NULL;
    pyobj_redirect_kind kind;
    /* 旧的hook已在上方撤销，此处读到的是真正的vectorcall指针 */
    orig_vcall = PyVectorcall_Function(target);
    if (orig_vcall != NULL && target_type->tp_vectorcall_offset > 0) {
        kind = PYOBJ_REDIRECT_VCALL;
        slot = (vectorcallfunc *)((char *)target + target_type->tp_vectorcall_offset);
    } else {
        kind = PYOBJ_REDIRECT_TCALL;
    }
    int id = -1;
    for (int i = 0; i < PYOBJ_MAX_REDIRECTS; i++) {
        if (!pyobj_redirects[i].active) { id = i; break; }
    }
    if (id < 0) {
        PyErr_SetString(PyExc_RuntimeError, "too many redirects");
        return NULL;
    }
    pyobj_redirect_entry *e = &pyobj_redirects[id];
    Py_CLEAR(e->target);
    Py_CLEAR(e->wrapper);
    e->gen++;
    e->nesting = 0;
    e->kind = kind;
    e->orig_vcall = NULL;
    e->vcall_slot = NULL;
    e->tcall_patch = -1;

    pyobj_redirect_handle *h = PyMem_Malloc(sizeof(pyobj_redirect_handle));
    if (h == NULL) return PyErr_NoMemory();
    h->id = id;
    h->gen = e->gen;
    PyObject *capsule = PyCapsule_New(h, PYOBJ_HANDLE_CAPSULE, pyobj_redirect_capsule_free);
    if (capsule == NULL) { PyMem_Free(h); return NULL; }
    Py_INCREF(target);
    e->target = target;
    Py_INCREF(wrapper);
    e->wrapper = wrapper;
    if (kind == PYOBJ_REDIRECT_VCALL) {
        e->orig_vcall = orig_vcall;
        e->vcall_slot = slot;
        *slot = pyobj_redirect_vectorcall;
    } else {
        pyobj_tcall_patch *p = pyobj_find_tcall_patch(target_type);
        if (p == NULL) {
            int pi = -1;
            for (int i = 0; i < PYOBJ_MAX_TCALL_PATCHES; i++) {
                if (pyobj_tcall_patches[i].refcount <= 0) { pi = i; break; }
            }
            if (pi < 0) {
                Py_DECREF(capsule);
                Py_CLEAR(e->wrapper);
                Py_CLEAR(e->target);
                PyErr_SetString(PyExc_RuntimeError, "too many tp_call patches");
                return NULL;
            }
            p = &pyobj_tcall_patches[pi];
            p->tp = target_type;
            p->orig_call = target_type->tp_call;
            p->refcount = 0;
            target_type->tp_call = (ternaryfunc)pyobj_redirect_tcall;
        }
        p->refcount++;
        e->tcall_patch = (int)(p - pyobj_tcall_patches);
    }
    e->active = 1;
    PyObject *restore = PyCFunction_NewEx(&pyobj_redirect_restore_def, capsule, NULL);
    Py_DECREF(capsule);
    if (restore == NULL) {
        pyobj_redirect_deactivate(e);
        return NULL;
    }
    return restore;
}
#else
static PyObject *
redirect_function(PyObject *self, PyObject *args)
{
    PyErr_SetString(PyExc_NotImplementedError, "redirect_function() requires Python 3.9+");
    return NULL;
}
#endif

/*
 * List of functions to add to pyobj_extension in exec_pyobj_extension().
 */
static PyMethodDef pyobj_extension_functions[] = {
    { "convptr", (PyCFunction)convptr, METH_VARARGS, convptr_doc },
    { "py_incref", (PyCFunction)py_incref, METH_VARARGS, py_inc_doc },
    { "py_decref", (PyCFunction)py_decref, METH_VARARGS, py_dec_doc },
    { "getrealrefcount", (PyCFunction)getrealrefcount, METH_VARARGS, getrealref_doc },
    { "setrefcount", (PyCFunction)setrefcount, METH_VARARGS | METH_KEYWORDS, setref_doc },
    { "getrefcount_nogil", (PyCFunction)getrefcount_nogil, METH_VARARGS, getrefcount_nogil_doc },
    { "setrefcount_nogil", (PyCFunction)setrefcount_nogil, METH_VARARGS | METH_KEYWORDS, setrefcount_nogil_doc },
    { "list_in", (PyCFunction)list_in, METH_VARARGS | METH_KEYWORDS, list_in_doc },

    { "_list_setnull", (PyCFunction)_list_setnull, METH_VARARGS, "_list_setnull(lst,index)"},
    {"get_type_flag", (PyCFunction)get_type_flag, METH_VARARGS | METH_KEYWORDS, "get_type_flag(typeobj: type)"},
    {"set_type_flag", (PyCFunction)set_type_flag, METH_VARARGS | METH_KEYWORDS, "set_type_flag(typeobj: type, flag: int)"},
    {"set_type_base", (PyCFunction)set_type_base, METH_VARARGS | METH_KEYWORDS, "set_type_base(typeobj: type, base: type)"},
    {"set_type_bases", (PyCFunction)set_type_bases, METH_VARARGS | METH_KEYWORDS, "set_type_bases(typeobj: type, bases: tuple)"},
    {"set_type_mro", (PyCFunction)set_type_mro, METH_VARARGS | METH_KEYWORDS, "set_type_mro(typeobj: type, mro: tuple)"},
    {"get_type_subclasses", (PyCFunction)get_type_subclasses, METH_VARARGS | METH_KEYWORDS, "get_type_subclasses(typeobj: type)"},
    {"set_type_subclasses", (PyCFunction)set_type_subclasses, METH_VARARGS | METH_KEYWORDS, "set_type_subclasses(typeobj: type, subclasses: dict)"},
    {"set_type_subclasses_by_cls", (PyCFunction)set_type_subclasses_by_cls, METH_VARARGS | METH_KEYWORDS,
     "set_type_subclasses_by_cls(typeobj: type, cls: type)"},
    {"get_string_intern_dict", (PyCFunction)get_string_intern_dict, METH_NOARGS, get_string_intern_doc},
    {"redirect_function", (PyCFunction)redirect_function, METH_VARARGS, redirect_function_doc },
    { NULL, NULL, 0, NULL } /* marks end of array */
};

/*
 * Initialize pyobj_extension. May be called multiple times, so avoid
 * using static state.
 */
int exec_pyobj_extension(PyObject *module) {
    PyModule_AddFunctions(module, pyobj_extension_functions);
    PyModule_AddStringConstant(module, "__author__", "ekcbw");
    PyModule_AddStringConstant(module, "__version__", "1.2.8");
    PyModule_AddIntConstant(module, "_REFCNT_DELTA", REFCNT_DELTA);

    return 0; /* success */
}

/* Documentation for pyobj_extension. */
PyDoc_STRVAR(pyobj_extension_doc, u8"Provide the functions for manipulating underlying Python objects.");

static PyModuleDef_Slot pyobj_extension_slots[] = {
    {Py_mod_exec, exec_pyobj_extension},
    {Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED},
    {Py_mod_gil, Py_MOD_GIL_NOT_USED},
    {0, NULL}
};

static PyModuleDef pyobj_extension_def = {
    PyModuleDef_HEAD_INIT,
    "pyobj_extension",
    pyobj_extension_doc,
    0,              /* m_size */
    NULL,           /* m_methods */
    pyobj_extension_slots,
    NULL,           /* m_traverse */
    NULL,           /* m_clear */
    NULL,           /* m_free */
};

PyMODINIT_FUNC PyInit_pyobj_extension() {
    return PyModuleDef_Init(&pyobj_extension_def);
}
