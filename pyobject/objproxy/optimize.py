# 使用有向无环图(DAG)优化ObjChain生成的代码，减少中间变量的数量
import ast, heapq
from pyobject.objproxy.utils import *
from pyobject.objproxy.utils import to_source

MERGABLE_INFO = ["_alias_name"]

def _expand_node(node, subs):
    # 将AST中引用了已内联变量(subs: 变量名->定义语句)的Name节点替换为该变量的表达式AST（递归展开）
    if isinstance(node, ast.Name):
        producer = subs.get(node.id)
        if producer is not None:
            return _expand_value(producer, subs)
        return node
    for field, value in ast.iter_fields(node):
        if isinstance(value, list):
            for i, item in enumerate(value):
                if isinstance(item, ast.AST):
                    value[i] = _expand_node(item, subs)
        elif isinstance(value, ast.AST):
            setattr(node, field, _expand_node(value, subs))
    return node

def _expand_value(stat, subs):
    # 展开定义语句stat的赋值右值表达式；subs为上层上下文的变量替换表
    # 每个被内联的变量只会被使用一次，因此可以直接复用其AST节点（无需复制）
    value = stat.get_ast().body[0].value
    if stat.subs: # 该语句自身内联过的变量也要展开
        subs = dict(subs)
        subs.update(stat.subs)
    return _expand_node(value, subs)

class Statement: # 图节点（一条语句）
    def __init__(self,graph,code,varname,dependency_vars,extra_info=None):
        self.graph = graph
        self.code = code
        self.var = varname
        self.extra_info = extra_info or {}
        self.removed = False
        self.depends = set()
        self.affects = set() # 在update_affects中初始化
        self.affects_cnt = 0 # 使用affect_cnt替代len(self.affects)，是由于变量可能重复出现，如func(var1, var1 ** 2)
        self.subs = {} # 已内联到本语句的变量名->定义语句（代码延迟到render时才展开）
        self.trimmed = False # 是否已去除变量赋值（代码延迟到render时才生成表达式）
        self.index = -1 # 语句在statements中的序号（用于按原顺序调度）
        self._ast = None # 延迟解析的代码AST
        for var in dependency_vars:
            self.depends.add(graph.get_node(var))
    def get_ast(self): # 延迟解析并缓存代码AST
        if self._ast is None:
            self._ast = ast.parse(self.code)
        return self._ast
    def is_inlinable(self): # 是否可作为代入源（var = expr形式的赋值语句）
        body = self.get_ast().body
        if len(body) != 1 or not isinstance(body[0],ast.Assign):
            return False
        return all(isinstance(target,ast.Name) for target in body[0].targets)
    def optimize_self(self, remove_internal_level=1, remove_export_type=True): # 如果自身是临时或未使用变量，则优化自身
        if not self.var or self.var in self.graph.no_optimize_vars:
            return
        # 只有一个影响语句时，将自身的值代入，否则直接删除自身
        if self.affects_cnt == 1:
            if not self.is_inlinable(): # 不是赋值语句（如import numpy as np、注释）
                return
            for affect in self.affects:
                affect.subs[self.var] = self # 延迟代入变量（render时才展开代码）
                affect.depends.remove(self)
                affect.depends |= self.depends # 将自身的依赖合并到影响语句的依赖
                self.merge_info_into(affect) # 合并自身的可合并信息
                self.graph.mark_dirty(affect) # 影响语句的代码已被修改，需要重新检查
            for dep in self.depends:
                dep.affects.remove(self)
                dep.affects |= self.affects
                dep.affects_cnt += self.affects_cnt - 1 # 更新计数
                self.graph.mark_dirty(dep) # 依赖语句的使用计数已改变
            #self.graph._remove_statement(self) # 不使用
            self.removed = True # 标记自身将被移除（不是真正删除）
        elif self.affects_cnt == 0: # 自身不影响任何其他语句
            body = self.get_ast().body
            if not body: # 空语句，如注释
                self.var = None
            elif len(body) == 1 and isinstance(body[0],ast.Assign):
                self.trimmed = True # 延迟去除变量赋值
                self.var = None
            # 其他情况不是赋值语句（如import numpy as np），保持不变
            if remove_internal_level >= 0 and\
                    self.extra_info.get("_eval_level",0) > remove_internal_level\
                    or remove_export_type and self.extra_info.get("_export_type",False)\
                    or self.extra_info.get("_optional_stat",False):
                for dep in self.depends:
                    dep.affects.remove(self)
                    dep.affects_cnt -= 1
                    self.graph.mark_dirty(dep)
                self.removed = True
    def render_code(self): # 生成最终代码文本（展开内联变量、处理trim）；未修改的语句直接返回原代码
        if not self.subs and not self.trimmed:
            return self.code
        if self.trimmed:
            node = _expand_node(self.get_ast().body[0].value, dict(self.subs))
            self.code = to_source(node).strip()
        else:
            tree = _expand_node(self.get_ast(), dict(self.subs))
            self.code = to_source(tree).strip()
        return self.code
    def merge_info_into(self, stat, mergable=None): # 将自身的extra_info信息合并到stat
        if mergable is None:mergable = MERGABLE_INFO
        for key in self.extra_info:
            if key not in mergable:continue
            stat.extra_info[key] = self.extra_info[key]
    def __str__(self):
        return f"""<Statement `{self.code}` var={self.var!r} \
depends={[dep.var for dep in self.depends]} \
affects={[affect.var or ReprWrapper('<stat>') for affect in self.affects]} \
(cnt:{self.affects_cnt}) extra_info={self.extra_info}\
{' removed=True' if self.removed else ''}>"""
    __repr__ = __str__

class VarGraph:
    def __init__(self,codes,code_vars,no_optimize_vars=None):
        self.vars={}
        self.statements=[]
        self.no_optimize_vars = no_optimize_vars if no_optimize_vars \
                                is not None else [] # 不优化的变量
        for code, code_var in zip(codes,code_vars):
            statement = Statement(self,code,*code_var)
            statement.index = len(self.statements)
            self.statements.append(statement)
            if code_var[0] is not None:
                self.vars[code_var[0]] = statement
        self.update_affects()
        self._render_done = False
        # 优化调度：_heap为当前轮次待检查的语句(按原顺序)，_next_round为下一轮待检查的语句
        self._heap = [(stat.index, stat) for stat in self.statements]
        heapq.heapify(self._heap)
        self._pending = set(self.statements)
        self._next_round = set()
        self._cur_index = -1
    def get_node(self,name):
        return self.vars[name]
    def update_affects(self): # 更新每个节点的影响的语句
        for stat in self.statements:
            for depend in stat.depends:
                depend.affects.add(stat)
                depend.affects_cnt += 1
    def mark_dirty(self, stat): # 标记语句需要重新检查：本轮后面的语句立即检查，前面的语句下一轮检查
        if stat.removed:
            return
        if stat.index > self._cur_index:
            if stat not in self._pending:
                self._pending.add(stat)
                heapq.heappush(self._heap,(stat.index,stat))
        elif stat not in self._next_round:
            self._next_round.add(stat)
    def _remove_statement(self,stat): # 直接从statements列表移除语句
        assert stat.graph is self
        self.statements.remove(stat)
        if stat.var is not None:
            self.vars.pop(stat.var,None)
    def clear_removed_statements(self): # 清除removed设为True的语句
        if not any(stat.removed for stat in self.statements):
            return
        kept = []
        for stat in self.statements:
            if stat.removed:
                if stat.var is not None:
                    self.vars.pop(stat.var,None)
            else:
                kept.append(stat)
        self.statements = kept
    def optimize(self, remove_internal_level=1, remove_export_type=True): # 执行一轮优化，返回是否还有下一轮需要检查的语句
        self._cur_index = -1
        while self._heap:
            _, stat = heapq.heappop(self._heap)
            self._pending.discard(stat)
            self._cur_index = stat.index
            if stat.removed:
                continue
            stat.optimize_self(remove_internal_level,remove_export_type)
        self.clear_removed_statements()
        if self._next_round:
            self._heap = [(stat.index,stat) for stat in self._next_round \
                          if not stat.removed]
            heapq.heapify(self._heap)
            self._pending = set(stat for _,stat in self._heap)
            self._next_round = set()
            return True
        return False
    def render(self): # 延迟生成最终代码（展开已内联的变量、处理trim）
        if self._render_done:
            return
        for stat in self.statements:
            if not stat.removed:
                stat.render_code()
        self._render_done = True
    def get_code(self, indent=True):
        # indent=True时按_eval_level缩进，以区分外层与内层变量
        self.render()
        return format_code(((stat.code, stat.extra_info.get("_eval_level",0))
                            for stat in self.statements if not stat.removed), indent)

def import_optimizer(graph):
    # 将__import__函数调用改为import语句，并去掉无用的__import__，就地修改graph
    for stat in graph.statements:
        if "__import__" not in stat.code: # 快速跳过非import语句，避免ast.parse
            continue
        try:
            stat.code = optimize_import(stat.code)
        except NotAnImportError:pass

    graph.clear_removed_statements()

def import_alias_optimizer(graph):
    for stat in graph.statements:
        if stat.extra_info.get("_alias_name") is not None: # 重命名模块别名
            pre_var = stat.var
            stat.var = stat.extra_info["_alias_name"]
            stat.code = rename_var(stat.code, {pre_var: stat.var})
            for affect in stat.affects:
                affect.code = rename_var(affect.code, {pre_var: stat.var})
                if pre_var in graph.vars:
                    del graph.vars[pre_var]
                graph.vars[stat.var] = stat

def unused_import_optimizer(graph):
    for stat in graph.statements:
        if is_unused_import(stat.code):
            stat.remove = True # 标记为将被移除
    graph.clear_removed_statements()

def optimize_code(codes, code_vars, no_optimize_vars=None,
                  remove_internal_level=1, remove_export_type=True,
                  optimize_imports=True, indent=True):
    # no_optimize_vars: 不能移除的变量名的列表
    # remove_internal_level: 移除层数>=这个值的代码 (设为负数如-1则不移除，层数越小移除越多)
    # remove_export_type: 移除无用的类型导出，如str(var)
    graph = VarGraph(codes,code_vars,no_optimize_vars)
    if optimize_imports:
        import_optimizer(graph) # 避免__import__()的调用本身在后续被优化
    while graph.optimize(remove_internal_level,remove_export_type):
        pass
    graph.render() # 展开已内联的变量（后续import相关优化直接处理代码文本）
    if optimize_imports:
        import_alias_optimizer(graph)
        import_optimizer(graph)
        unused_import_optimizer(graph)
    return graph.get_code(indent)

def test():
    raw = """\
submod = __import__("module.sub.submod").sub.submod
temp_var = [1,2,3]
unused_var = submod.func(temp_var)"""
    print("\nRaw:\n", raw, sep="")
    print("\nOptimized:\n",optimize_code(raw.splitlines(),
            [("submod",[]),("temp_var",[]),
             ("unused_var",["submod","temp_var"])]), sep="")

if __name__=="__main__":test()
