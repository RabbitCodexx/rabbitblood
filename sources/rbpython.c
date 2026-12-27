// Compile once against CPython's stable ABI. Generated stubs need no Python headers.
#define PY_SSIZE_T_CLEAN
#define Py_LIMITED_API 0x030B0000
#include <Python.h>
#include <stdint.h>
#include <limits.h>

typedef struct { const char *name; void *(*call)(void *,void *); } Binding;
extern int32_t blood_cdylib_last_trap(void);
static PyMethodDef methods[257];
static struct PyModuleDef module={PyModuleDef_HEAD_INIT,NULL,NULL,-1,methods};

void *rbpy_init(const char *name,Binding *bindings,int n) {
    if(n<1 || n>256) {
        PyErr_SetString(PyExc_ImportError,"invalid Blood method table");
        return NULL;
    }
    module.m_name=name;
    for(int i=0;i<n;i++) {
        methods[i].ml_name=bindings[i].name;
        methods[i].ml_meth=(PyCFunction)bindings[i].call;
        methods[i].ml_flags=METH_VARARGS;
    }
    return PyModule_Create(&module);
}
int rbpy_arity(PyObject *args,int n) {
    if (PyTuple_Size(args)==n) return 1;
    PyErr_SetString(PyExc_TypeError,"incorrect number of positional arguments");
    return 0;
}
int rbpy_trapped(void) {
    if(!blood_cdylib_last_trap()) return 0;
    PyErr_SetString(PyExc_RuntimeError,"native Blood call trapped");
    return 1;
}
int rbpy_number(PyObject *args,int i,double *v) {
    *v=PyFloat_AsDouble(PyTuple_GetItem(args,i));
    return !PyErr_Occurred();
}
int rbpy_signed(PyObject *args,int i,int bits,long long *v) {
    *v=PyLong_AsLongLong(PyTuple_GetItem(args,i));
    if(PyErr_Occurred()) return 0;
    if(bits<64 && (*v < -(1LL<<(bits-1)) || *v >= (1LL<<(bits-1)))) {
        PyErr_SetString(PyExc_OverflowError,"value outside signed Blood range");
        return 0;
    }
    return 1;
}
int rbpy_unsigned(PyObject *args,int i,int bits,unsigned long long *v) {
    *v=PyLong_AsUnsignedLongLong(PyTuple_GetItem(args,i));
    if(PyErr_Occurred()) return 0;
    if(bits<64 && *v >= (1ULL<<bits)) {
        PyErr_SetString(PyExc_OverflowError,"value outside unsigned Blood range");
        return 0;
    }
    return 1;
}
int rbpy_bytes(PyObject *args,int i,const unsigned char **ptr,size_t *size) {
    char *data=NULL;
    Py_ssize_t n=0;
    if(PyBytes_AsStringAndSize(PyTuple_GetItem(args,i),&data,&n)<0) return 0;
    *ptr=(const unsigned char *)(n ? data : "");
    *size=(size_t)n;
    return 1;
}
void *rbpy_out_number(double v) {return PyFloat_FromDouble(v);}
void *rbpy_out_signed(long long v) {return PyLong_FromLongLong(v);}
void *rbpy_out_unsigned(unsigned long long v) {return PyLong_FromUnsignedLongLong(v);}
