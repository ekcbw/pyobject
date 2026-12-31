from time import perf_counter
import random
try:
    from pyobject import ObjChain, ProxiedObj
except ImportError:
    import sys,os
    path = __file__
    for i in range(3):
        path = os.path.split(path)[0]
    sys.path.append(path) # 加入当前pyobject库所在的目录
    from pyobject import ObjChain, ProxiedObj

REPEAT_TIMES = 20000

def test_perf(use_objproxy=True):
    chain = ObjChain(export_trivial_obj=False)
    class Cls:
        def __init__(self, value=None):
            self.attr = value
        def meth(self):
            return self.attr
        __call__ = meth
        def __add__(self, other):
            return Cls(other)

    if use_objproxy:
        Cls = chain.add_existing_obj(Cls,"Cls")

    obj1, obj2 = Cls(1), Cls(42)
    obj1.attr, obj2.attr = obj2, obj1
    start = perf_counter()
    for _ in range(REPEAT_TIMES):
        op = random.randint(0,3)
        if op == 0:
            new_obj = obj1 + obj2
            obj1, obj2 = obj2, new_obj
        elif op == 1:
            new_obj = obj1.attr
            obj1, obj2 = obj2, new_obj
        elif op == 2:
            new_obj = obj1() #obj1.meth()
            obj1, obj2 = obj2, new_obj
        elif op == 3:
            obj1.attr = obj1
    print(f"test_perf use_objproxy={use_objproxy}: {perf_counter()-start:.9f}s")

def test_perf_proxycls(use_objproxy=True): # 多种操作都会生成新的变量代理，覆盖proxyCls按类型缓存的代理类
    chain = ObjChain(export_trivial_obj=False)
    class Cls:
        def __init__(self, value=None):
            self.attr = value
        def meth(self):
            return self.attr
        __call__ = meth
        def __str__(self):
            return "Cls"
        def __add__(self, other):
            return Cls(self.attr + other)

    if use_objproxy:
        Cls = chain.add_existing_obj(Cls,"Cls")
    items = [1, 1.5, "str", (1,), None]
    if use_objproxy:
        items = chain.add_existing_obj(items,"items")

    obj = Cls(0)
    start = perf_counter()
    for i in range(REPEAT_TIMES):
        obj = obj + 1 # 产生新的Cls变量代理
        value = obj.attr # 产生新的int变量代理
        num = obj() # 调用返回int，同样产生新的变量代理
        value = value + num # 两个int代理相加
        text = str(obj) # 类型转换（导出运算）
        flag = bool(obj) # 布尔运算（导出运算）
        item = items[i % len(items)] # 多种内置类型轮流产生变量代理
        items[0] = value # 容器赋值
    print(f"test_perf_proxycls use_objproxy={use_objproxy}: {perf_counter()-start:.9f}s")

if __name__=="__main__":
    print(f"Repeat {REPEAT_TIMES} times:")
    test_perf(True)
    test_perf(False)
    test_perf_proxycls(True)
    test_perf_proxycls(False)
