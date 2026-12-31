"""A multifunctional all-in-one utility tool for managing internal Python \
objects, compatible with nearly all Python 3 versions.
"""
import sys, types
from warnings import warn
from pprint import pprint
from inspect import isfunction,ismethod
try:
    from types import WrapperDescriptorType,MethodWrapperType,\
                      MethodDescriptorType,ClassMethodDescriptorType
except ImportError: # 低于3.7的版本
    from typing import WrapperDescriptorType,MethodWrapperType,\
                       MethodDescriptorType
    ClassMethodDescriptorType = type(dict.__dict__["fromkeys"])

__version__="1.3.6"

__all__=["objectname","bases","describe","desc"]
_always_ignored_names=["__builtins__"]

BASIC_TYPES = (int, float, str, bytes, bytearray,
               list, tuple, dict, set)
MAXLENGTH = 150

def isfunc(obj):
    # 判断一个对象是否为函数或方法
    if isfunction(obj) or ismethod(obj):return True
    # 使用typing而不用types.WrapperDescriptorType是为了与旧版本兼容
    func_types=[types.LambdaType,types.BuiltinFunctionType,
                types.BuiltinMethodType,WrapperDescriptorType,
                MethodWrapperType,MethodDescriptorType,
                ClassMethodDescriptorType]
    for type_ in func_types:
        if isinstance(obj,type_):
            return True
    return False

def objectname(obj):
    # 返回对象的全名，类似__qualname__属性
    # if hasattr(obj,"__qualname__"):return obj.__qualname__
    if not obj.__class__==type:obj=obj.__class__
    if not hasattr(obj,"__module__") or obj.__module__=="__main__":
        return obj.__name__
    return "{}.{}".format(obj.__module__,obj.__name__)

def bases(obj,level=0,tab=4,file=None):
    # 打印对象的基类
    if file is None:file=sys.stdout
    if not obj.__class__==type:obj=obj.__class__
    if obj.__bases__:
        if level:print(' '*(level*tab),end='',file=file)
        print(*obj.__bases__,sep=',',file=file)
        for cls in obj.__bases__:
            bases(cls,level,tab,file)

_trans_table=str.maketrans("\n\t","  ") # 替换特殊字符为空格
def shortrepr(obj,maxlength=None,repr_func=None):
    if repr_func is None:repr_func = repr
    if maxlength is None:maxlength = MAXLENGTH
    result=repr_func(obj).translate(_trans_table)
    if len(result)>maxlength:
        return result[:maxlength]+"..."
    return result

def describe(obj,level=0,maxlevel=1,tab=4,verbose=False,file=None,
             maxlength=None,ignore_funcs=False):
    '''"Describe" an object by printing its attributes.
Parameters:
maxlevel: The number of levels to print the object's attributes.
tab: The number of spaces for indentation, default is 4.
verbose: Whether to output attributes starting with "_" (e.g., __init__).
maxlength: The maximum output length of one object.
ignore_funcs: If set to True, methods or functions of the object will not be output.
file: A file-like object for printing output.
'''
    if file is None:file=sys.stdout
    if level==maxlevel:
        result=repr(obj)
        if result.startswith('[') or result.startswith('{'):pprint(obj,stream=file)
        else:print(result,file=file)
    elif level>maxlevel:
        raise ValueError("level is larger than maxlevel")
    else:
        print(shortrepr(obj,maxlength)+': ',file=file)
        if isinstance(obj, type):
            print(' '*tab*(level+1),end='',file=file)
            print("Base classes of the object:",file=file)
            bases(obj,level+1,tab,file)
            print(file=file)
        if verbose or type(obj) not in BASIC_TYPES or level == 0: # 基本类型（不包括子类）不在第一层时不展示属性
            for attr in dir(obj):
                if verbose or not attr.startswith("_"):
                    try:
                        value = getattr(obj,attr)
                    except AttributeError:
                        print(' '*tab*(level+1)+attr+": <AttributeError!>",file=file)
                        continue
                    if ignore_funcs and isfunc(value):
                        continue
                    print(' '*tab*(level+1)+attr+": ",end='',file=file)
                    if attr in _always_ignored_names or (
                            level+1<maxlevel
                            and (verbose or type(value) not in BASIC_TYPES)
                            and not isfunc(value)
                            and not isinstance(value,types.ModuleType)):
                        describe(value,level+1,maxlevel,tab,verbose,file,maxlength,ignore_funcs)
                    else:
                        print(shortrepr(value,maxlength),file=file)
        if isinstance(obj, list):
            print("\n"+' '*tab*(level+1),end='',file=file)
            print("List items of the object:",file=file)
            for i,item in enumerate(obj):
                print(' '*tab*(level+1)+"[%d]: "%i,end='',file=file)
                describe(item,level+1,maxlevel,tab,verbose,file,maxlength,ignore_funcs)
        if isinstance(obj, dict):
            print("\n"+' '*tab*(level+1),end='',file=file)
            print("Dictionary items of the object:",file=file)
            for key in obj.keys():
                print(' '*tab*(level+1)+"[%s]: "%repr(key),end='',file=file) # %s：key可能是元组
                try:
                    describe(obj[key],level+1,maxlevel,tab,verbose,file,maxlength,ignore_funcs)
                except KeyError:
                    print("<KeyError!>",file=file)

desc = describe #别名

# 导入其他子模块中的函数和类
try:
    from pyobject.browser import browse
    __all__.append("browse")
except Exception:warn("Failed to import module pyobject.browser.")
try:
    from pyobject.search import make_list,make_iter,search
    __all__.extend(["make_list","make_iter","search"])
except Exception:warn("Failed to import pyobject.search.")

try:
    from pyobject.code import Code
    __all__.append("Code")
except Exception:warn("Failed to import pyobject.code.")
try:
    from pyobject.pyobj_extension import *
    __all__.extend(["convptr","py_incref","py_decref","getrealrefcount",
                    "setrefcount","list_in","getrefcount_nogil","setrefcount_nogil",
                    "get_type_flag","set_type_flag","set_type_base","set_type_bases",
                    "set_type_mro","get_type_subclasses","set_type_subclasses",
                    "set_type_subclasses_by_cls","get_string_intern_dict",
                    "redirect_function"])
except Exception:warn("Failed to import pyobject.pyobj_extension.")
try:
    from pyobject.objproxy import ObjChain,ProxiedObj,unproxy_obj
    __all__.extend(["ObjChain","ProxiedObj","unproxy_obj"])
except Exception as err:
    warn("Failed to import pyobject.objproxy (%s): %s"%(type(err).__name__,err))

if __name__=="__main__":
    describe(type,verbose=True)
