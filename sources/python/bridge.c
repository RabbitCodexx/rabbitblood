#define PY_SSIZE_T_CLEAN
#define Py_LIMITED_API 0x030B0000
#include <Python.h>
#include "rabbit.h"

static int ok(void) {
    if (!blood_cdylib_last_trap()) return 1;
    PyErr_SetString(PyExc_RuntimeError,"Blood refused the native call");
    return 0;
}

static PyObject *lerp(PyObject *module, PyObject *args) {
    double x,y,t;
    if (!PyArg_ParseTuple(args,"ddd:lerp",&x,&y,&t)) return NULL;
    double r=rb_lerp(x,y,t);
    return ok() ? PyFloat_FromDouble(r) : NULL;
}

static PyObject *lines(PyObject *module, PyObject *args) {
    const char *p;
    Py_ssize_t n;
    if (!PyArg_ParseTuple(args,"y#:lines",&p,&n)) return NULL;
    uint64_t r=rb_lines((const uint8_t *)(n?p:""),(size_t)n);
    return ok() ? PyLong_FromUnsignedLongLong(r) : NULL;
}

static PyMethodDef methods[]={
    {"lerp",lerp,METH_VARARGS,"Linear interpolation using native Blood."},
    {"lines",lines,METH_VARARGS,"Count LF bytes in an immutable byte string."},
    {NULL,NULL,0,NULL}
};
static struct PyModuleDef def={PyModuleDef_HEAD_INIT,"rabbitblood",NULL,-1,methods};
PyMODINIT_FUNC PyInit_rabbitblood(void) { return PyModule_Create(&def); }
