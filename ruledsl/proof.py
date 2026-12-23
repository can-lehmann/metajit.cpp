# Copyright 2026 Can Joshua Lehmann
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

from dataclasses import dataclass, field
from itertools import product
import warnings

import z3

from . import ast
from .semantics import Value, bit_reverse, clz, emit, mul_high_u, popcount, resize_bits
from .source import SourceError
from .typecheck import KNOWN_BITS_FUNCTIONS, check
from .types import ConcreteType


@dataclass(frozen=True)
class ConcreteValue:
    type: ConcreteType
    value: int
    poison: bool
    ub: bool = False


@dataclass(frozen=True)
class Counterexample:
    inputs: dict[str, ConcreteValue]
    before: ConcreteValue
    after: ConcreteValue | None
    known_bits: dict[str, tuple[int, int]] = field(default_factory=dict)


@dataclass(frozen=True)
class Calculation:
    value: z3.ExprRef | ConcreteType
    valid: z3.BoolRef


class ProofError(SourceError):
    def __init__(self, message, node, source, filename, instantiation, counterexample=None):
        self.instantiation = instantiation
        self.counterexample = counterexample
        super().__init__(message, node.span, source, filename)


class UnprovedWidthsWarning(UserWarning):
    pass


def concrete_value(value, model):
    return ConcreteValue(value.type, model.eval(value.bits, model_completion=True).as_long(),
                         z3.is_true(model.eval(value.poison, model_completion=True)),
                         z3.is_true(model.eval(value.ub, model_completion=True)))


def format_value(value):
    result = f"{value.type.name} = {value.value}, poison={str(value.poison).lower()}"
    if value.ub:
        result += ", undefined behaviour"
    return result


class Prover:
    def __init__(self, checked, assignment, source, filename, timeout_ms):
        self.checked = checked
        self.assignment = assignment
        self.source = source
        self.filename = filename
        self.solver = z3.Solver()
        self.solver.set(timeout=timeout_ms)
        self.inputs = {}
        self.calculations = {}
        self.known_bits = {}
        self.select_condition = None
        self.shift_counts = []
        self.divisor = None
        self.before = self.pattern(checked.rule.pattern, introduce=True)
        self.used_mask = None
        if checked.used_bits_binding is not None:
            name = checked.used_bits_binding
            mask = Value.fresh(name, self.before.type, may_be_poison=False)
            self.inputs[name] = mask
            self.calculations[name] = Calculation(mask.bits, z3.BoolVal(True))
            self.used_mask = mask.bits
        self.after = None
        self.conditions = z3.BoolVal(True)

    def type_of(self, node):
        return self.checked.type_of(node, self.assignment)

    def error(self, node, message, model=None):
        types = [f"result={self.before.type.name}"]
        types.extend(f"{name}={self.assignment[variable].name}"
                     for name, variable in self.checked.type_variables.items())
        message = f"rule {self.checked.rule.name!r} ({', '.join(types)}): {message}"
        counterexample = None
        if model is not None:
            inputs = {name: concrete_value(value, model) for name, value in self.inputs.items()}
            before = concrete_value(self.before, model)
            after = concrete_value(self.after, model) if self.after is not None else None
            known_bits = {name: tuple(model.eval(mask, model_completion=True).as_long()
                                     for mask in masks)
                          for name, masks in self.known_bits.items()}
            counterexample = Counterexample(inputs, before, after, known_bits)
            lines = [message, "counterexample:"]
            lines.extend(f"  {name}: {format_value(value)}" for name, value in inputs.items())
            lines.extend(f"  {name}: known_zeros={zeros:#x}, known_ones={ones:#x}"
                         for name, (zeros, ones) in known_bits.items())
            lines.append(f"  source: {format_value(before)}")
            if after is not None:
                lines.append(f"  replacement: {format_value(after)}")
            message = "\n".join(lines)
        raise ProofError(message, node, self.source, self.filename,
                         self.assignment, counterexample)

    def query(self, node, *conditions, splits=()):
        if splits:
            outside = z3.Or(*(z3.And(*(term != i for i in values)) for term, values in splits))
            if self.query(node, outside, *conditions) == z3.sat:
                return z3.sat
            condition = z3.And(*conditions)
            cases = [[(term, z3.BitVecVal(i, term.size())) for i in values]
                     for term, values in splits]
            for bindings in product(*cases):
                specialized = z3.simplify(z3.substitute(condition, *bindings))
                if z3.is_false(specialized):
                    continue
                if self.query(node, specialized, *(term == value for term, value in bindings)) == z3.sat:
                    return z3.sat
            return z3.unsat
        result = self.solver.check(*conditions)
        if result == z3.unknown:
            self.error(node, f"Z3 could not decide the proof: {self.solver.reason_unknown()}")
        return result

    def pattern(self, node, introduce=False):
        if isinstance(node, ast.Typed):
            return self.pattern(node.value, introduce)
        if isinstance(node, ast.Number):
            return Value.constant(node.value, self.type_of(node))
        if isinstance(node, ast.Name):
            if introduce and node.name not in self.inputs:
                info = self.checked.bindings[node.name]
                self.inputs[node.name] = Value.fresh(node.name, self.type_of(node),
                                                     info.kind != "constant")
            if node.name in self.inputs:
                return self.inputs[node.name]
            bits = self.calculations[node.name].value
            if self.checked.bindings[node.name].kind == "condition":
                bits = z3.If(bits, z3.BitVecVal(1, 1), z3.BitVecVal(0, 1))
            return Value(bits, z3.BoolVal(False), self.type_of(node))
        args = [self.pattern(arg, introduce) for arg in node.args]
        if introduce and node.name == "DivU":
            self.divisor = args[1].bits
        if introduce and node.name == "Select" and self.select_condition is None:
            self.select_condition = args[0].bits
        if introduce and node.name in {"Shl", "ShrU", "ShrS", "RotL", "RotR"}:
            count = args[1].bits
            if (count.decl().kind() == z3.Z3_OP_UNINTERPRETED and
                    not any(count.eq(previous) for previous in self.shift_counts)):
                self.shift_counts.append(count)
        return emit(node.name, args, self.type_of(node))

    def expression(self, node):
        info = self.checked.expressions[node]
        valid = z3.BoolVal(True)
        if isinstance(node, ast.Number):
            value = z3.BitVecVal(node.value, self.type_of(node).width)
        elif isinstance(node, ast.Name):
            if node.name in self.calculations:
                return self.calculations[node.name]
            if info.kind == "type":
                value = self.type_of(node)
            else:
                value = self.inputs[node.name].bits
        elif isinstance(node, ast.Unary):
            operand = self.expression(node.operand)
            valid = operand.valid
            if node.operator == "not":
                value = z3.Not(operand.value)
            elif node.operator == "-":
                value = -operand.value
            elif node.operator == "~":
                value = ~operand.value
            else:
                value = operand.value
        elif isinstance(node, ast.Binary):
            left = self.expression(node.left)
            right = self.expression(node.right)
            a, b = left.value, right.value
            valid = z3.And(left.valid, right.valid)
            if node.operator == "and":
                value = z3.And(a, b)
                valid = z3.And(left.valid, z3.Implies(a, right.valid))
            elif node.operator == "or":
                value = z3.Or(a, b)
                valid = z3.And(left.valid, z3.Implies(z3.Not(a), right.valid))
            elif node.operator == "+":
                value = a + b
            elif node.operator == "-":
                value = a - b
            elif node.operator == "*":
                value = a * b
            elif node.operator == "&":
                value = a & b
            elif node.operator == "|":
                value = a | b
            elif node.operator == "^":
                value = a ^ b
            elif node.operator == "//":
                value = z3.UDiv(a, b)
                valid = z3.And(valid, b != 0)
            elif node.operator == "%":
                value = z3.URem(a, b)
                valid = z3.And(valid, b != 0)
            elif node.operator == "<<":
                value = a << b
                valid = z3.And(valid, z3.ULT(b, a.size()))
            elif node.operator == ">>":
                value = z3.LShR(a, b)
                valid = z3.And(valid, z3.ULT(b, a.size()))
            else:
                self.error(node, f"unsupported calculation operator {node.operator!r}")
        elif isinstance(node, ast.Compare):
            left = self.expression(node.operands[0])
            valid = left.valid
            value = z3.BoolVal(True)
            for op, operand in zip(node.operators, node.operands[1:]):
                right = self.expression(operand)
                valid = z3.And(valid, z3.Implies(value, right.valid))
                condition = self.compare(op, left.value, right.value)
                value = z3.And(value, condition)
                left = right
        elif isinstance(node, ast.Call):
            if node.name in KNOWN_BITS_FUNCTIONS:
                name = node.args[0].name
                if name not in self.known_bits:
                    operand = self.inputs[name]
                    zeros = z3.FreshConst(operand.bits.sort(), prefix=f"known_zeros_{name}")
                    ones = z3.FreshConst(operand.bits.sort(), prefix=f"known_ones_{name}")
                    self.known_bits[name] = zeros, ones
                    self.solver.add(zeros & ones == 0,
                                    z3.Implies(z3.Not(operand.poison),
                                               z3.And(operand.bits & zeros == 0,
                                                      operand.bits & ones == ones)))
                zeros, ones = self.known_bits[name]
                if node.name == "umax":
                    return Calculation(~zeros, valid)
                return Calculation(zeros if node.name == "known_zeros" else ones, valid)
            args = [self.expression(arg) for arg in node.args]
            valid = z3.And(*(arg.valid for arg in args))
            if node.name == "width":
                value = z3.BitVecVal(args[0].value.width, self.type_of(node).width)
            elif node.name == "bits":
                value = resize_bits(args[0].value, self.type_of(node).width)
            elif node.name == "clz":
                value = clz(args[0].value)
            elif node.name == "bit_reverse":
                value = bit_reverse(args[0].value)
            elif node.name == "rot_l":
                value = z3.RotateLeft(args[0].value, args[1].value)
            elif node.name == "rot_r":
                value = z3.RotateRight(args[0].value, args[1].value)
            elif node.name == "shr_s":
                value = args[0].value >> args[1].value
                valid = z3.And(valid, z3.ULT(args[1].value, args[0].value.size()))
            elif node.name in {"div_s", "mod_s"}:
                left, right = args[0].value, args[1].value
                if node.name == "div_s":
                    value = left / right
                else:
                    value = z3.SRem(left, right)
                overflow = z3.And(left == 1 << (left.size() - 1), right == -1)
                valid = z3.And(valid, right != 0, z3.Not(overflow))
            elif node.name == "popcount":
                value = popcount(args[0].value)
            elif node.name == "lt_s":
                value = args[0].value < args[1].value
            elif node.name == "mul_high_u":
                value = mul_high_u(args[0].value, args[1].value)
            elif node.name == "ctz":
                bits = args[0].value
                width = self.type_of(node).width
                value = z3.BitVecVal(bits.size(), width)
                for index in range(bits.size() - 1, -1, -1):
                    value = z3.If(z3.Extract(index, index, bits) == 1,
                                  z3.BitVecVal(index, width), value)
            elif node.name == "min":
                value = z3.If(z3.ULE(args[0].value, args[1].value), args[0].value, args[1].value)
            elif node.name == "max":
                value = z3.If(z3.UGE(args[0].value, args[1].value), args[0].value, args[1].value)
            else:
                self.error(node, f"unsupported calculation function {node.name!r}")
        else:
            self.error(node, "unsupported calculation expression")
        return Calculation(value, z3.simplify(valid))

    def compare(self, op, left, right):
        if op == "==":
            return z3.BoolVal(left == right) if isinstance(left, ConcreteType) else left == right
        if op == "!=":
            return z3.BoolVal(left != right) if isinstance(left, ConcreteType) else left != right
        if op == "<":
            return z3.ULT(left, right)
        if op == "<=":
            return z3.ULE(left, right)
        if op == ">":
            return z3.UGT(left, right)
        if op == ">=":
            return z3.UGE(left, right)
        raise ValueError(op)

    def prove(self, refinement=True):
        for statement in self.checked.rule.body:
            if isinstance(statement, ast.Condition) and statement.kind == "where":
                continue
            calculation = self.expression(statement.value)
            if self.query(statement, self.conditions, z3.Not(calculation.valid)) == z3.sat:
                self.error(statement, "calculation may be undefined before its guard", self.solver.model())
            if isinstance(statement, ast.Binding):
                self.calculations[statement.name] = calculation
            else:
                self.conditions = z3.And(self.conditions, calculation.value)
        if self.query(self.checked.rule, self.conditions) == z3.unsat:
            self.error(self.checked.rule, "checks cannot hold for this type instantiation; "
                       "restrict the types with where")
        defined = z3.Not(self.before.ub)
        if self.query(self.checked.rule, self.conditions, defined,
                      z3.Not(self.before.poison)) == z3.unsat:
            self.error(self.checked.rule, "source is always poison or undefined under its checks "
                       "for this type instantiation; restrict the types with where")
        if not refinement:
            return
        self.after = self.pattern(self.checked.rule.replacement)
        different = self.before.bits != self.after.bits
        if self.used_mask is not None:
            different = ((self.before.bits ^ self.after.bits) & self.used_mask) != 0
        violation = z3.Or(self.after.poison, different)
        splits = ()
        if self.select_condition is not None:
            splits = [(self.select_condition, range(2))]
        elif len(self.shift_counts) >= 2:
            splits = [(count, range(count.size())) for count in self.shift_counts[:2]]
        elif self.divisor is not None:
            splits = [(self.divisor, [1 << i for i in range(self.divisor.size())])]
        if (self.query(self.checked.rule, self.conditions, defined, self.after.ub) == z3.sat or
                self.query(self.checked.rule, self.conditions, defined,
                           z3.Not(self.before.poison), violation, splits=splits) == z3.sat):
            self.error(self.checked.rule, "could not prove refinement", self.solver.model())


def ir_types(checked, assignment):
    spans = (checked.rule.pattern.span, checked.rule.replacement.span)
    return {assignment[info.type] for node, info in checked.expressions.items()
            if info.type is not None and any(span.start <= node.span.start and node.span.end <= span.end
                                            for span in spans)}


def prove(source, filename="<string>", timeout_ms=120000, *, used_bits=False):
    if timeout_ms <= 0:
        raise ValueError("proof timeout must be positive")
    checked_rules = check(source, filename, used_bits=used_bits)
    for checked in checked_rules:
        unproved = []
        for assignment in checked.instantiations:
            refinement = not checked.rule.small_widths_only or all(
                type_.width <= 16 for type_ in ir_types(checked, assignment))
            Prover(checked, assignment, source, filename, timeout_ms).prove(refinement)
            if not refinement:
                unproved.append(assignment)
        if unproved:
            if len(unproved) == len(checked.instantiations):
                raise ProofError("SORRY_Z3_SMALL_WIDTHS requires an instantiation with all widths "
                                 "at most 16 bits", checked.rule, source, filename, unproved[0])
            types = sorted({type_.name for assignment in unproved for type_ in ir_types(checked, assignment)
                            if type_.width > 16})
            warnings.warn(f"{filename}: rule {checked.rule.name!r}: SORRY_Z3_SMALL_WIDTHS leaves "
                          f"{len(unproved)} instantiations involving {', '.join(types)} unproved",
                          UnprovedWidthsWarning, stacklevel=2)
    return checked_rules
