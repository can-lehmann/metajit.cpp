// Copyright 2025 Can Joshua Lehmann
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "diff.hpp"

#include "../../unittest.cpp/unittest.hpp"

using namespace metajit;
using namespace metajit::test;

void mul_high_u_boundaries(Builder& builder, TestData& data) {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    uint64_t mask = type_mask(type);
    for (uint64_t bits : {uint64_t(0), uint64_t(1), mask >> 1, (mask >> 1) + 1, mask}) {
      Value* a = data.input(RandomRange(type, bits, bits));
      Value* b = data.input(RandomRange(type));
      Value* dirty = builder.build_add(a, builder.build_const(type, mask));
      data.output(builder.build_mul_high_u(a, b));
      data.output(builder.build_mul_high_u(b, a));
      data.output(builder.build_mul_high_u(dirty, b));
      data.output(builder.build_add(builder.build_mul_high_u(a, b), a));
    }
  }
}

void mul_high_u_semantics() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    size_t width = type_width(type);
    uint64_t mask = type_mask(type);
    for (uint64_t a : {uint64_t(0), uint64_t(1), uint64_t(3), (mask >> 1) + 1, mask}) {
      for (uint64_t b : {uint64_t(0), uint64_t(1), uint64_t(3), (mask >> 1) + 1, mask}) {
        uint64_t expected = uint64_t((__uint128_t(a) * b) >> width);
        Value* folded = builder.fold_mul_high_u(builder.build_const(type, a), builder.build_const(type, b));
        unittest_assert(dynamic_cast<Const*>(folded));
        unittest_assert(((Const*) folded)->value() == expected);
        Interpreter::Bits actual = Interpreter::Bits::constant(type, a).mul_high_u(Interpreter::Bits::constant(type, b));
        unittest_assert(!actual.is_poison && actual.value == expected);
        KnownBits::Bits known = KnownBits::Bits::constant(type, a).mul_high_u(KnownBits::Bits::constant(type, b));
        unittest_assert(known.is_const() && known.value == expected);
      }
    }
    for (size_t bit = 0; bit < width; bit++) {
      Value* factor = builder.build_const(type, uint64_t(1) << bit);
      for (bool swapped : {false, true}) {
        Value* result = swapped ? builder.fold_mul_high_u(factor, block->arg(0)) : builder.fold_mul_high_u(block->arg(0), factor);
        if (bit == 0) {
          unittest_assert(dynamic_cast<Const*>(result));
          unittest_assert(((Const*) result)->value() == 0);
        } else {
          unittest_assert(dynamic_cast<ShrUInst*>(result));
          unittest_assert(((ShrUInst*) result)->arg(0) == block->arg(0));
          unittest_assert(((Const*) ((ShrUInst*) result)->arg(1))->value() == width - bit);
        }
      }
    }
    Interpreter::Bits poison = Interpreter::Bits::poison(type);
    Interpreter::Bits zero = Interpreter::Bits::constant(type, 0);
    unittest_assert(poison.mul_high_u(zero).is_poison);
    unittest_assert(zero.mul_high_u(poison).is_poison);
    KnownBits::Bits unknown(type, 0, 0);
    unittest_assert(!unknown.mul_high_u(unknown).is_const());
  }
}

void test_binop(DiffTestSuite& suite) {
  #define binop_type(name, type) \
    suite.diff_test(#name "_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), data.input(Type::type))); \
    }); \
    suite.diff_test(#name "_" #type "_imm").run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), RandomRange(Type::type).gen_const(builder))); \
    });

  #define binop(name, supports_bool) \
    if (supports_bool) { binop_type(name, Bool); } \
    binop_type(name, Int8); \
    binop_type(name, Int16); \
    binop_type(name, Int32); \
    binop_type(name, Int64);
  
  binop(add, false)
  binop(sub, false)
  binop(mul, false)
  binop(mul_high_u, false)

  binop(and, true)
  binop(or, true)
  binop(xor, true)

  binop(eq, false)
  binop_type(eq, Float32)
  binop_type(eq, Float64)
  binop(lt_u, false)
  binop(lt_s, false)

  for (Type type : {Type::Float32, Type::Float64}) {
    suite.diff_test(std::string("eq_bits_") + to_string(type)).run([type](Builder& builder, TestData& data) {
      Value* zero = data.input(RandomRange(type, 0, 0));
      uint64_t sign = uint64_t(1) << (type_size(type) * 8 - 1);
      Value* negative_zero = data.input(RandomRange(type, sign, sign));
      Value* nan = data.input(RandomRange(type, type_mask(type), type_mask(type)));
      data.output(builder.build_eq(zero, negative_zero));
      data.output(builder.build_eq(nan, nan));
    });
  }
}

void test_shift(DiffTestSuite& suite) {
  #define shift_type(name, type) \
    suite.diff_test(#name "_" #type).run([](Builder& builder, TestData& data) { \
      Value* by = data.input(RandomRange(Type::type, 0, type_size(Type::type) * 8 - 1)); \
      data.output(builder.build_##name(data.input(Type::type), by)); \
    }); \
    suite.diff_test(#name "_" #type "_imm").run([](Builder& builder, TestData& data) { \
      Value* by = RandomRange(Type::type, 0, type_size(Type::type) * 8 - 1).gen_const(builder); \
      data.output(builder.build_##name(data.input(Type::type), by)); \
    }); \
    suite.diff_test(#name "_" #type "_imm1").run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), builder.build_const(Type::type, 1))); \
    });

  #define shift(name) \
    shift_type(name, Int8); \
    shift_type(name, Int16); \
    shift_type(name, Int32); \
    shift_type(name, Int64);

  shift(shr_u)
  shift(shr_s)
  shift(shl)
}

void test_div_mod(DiffTestSuite& suite) {
  #define div_mod_type(name, type) \
    suite.diff_test(#name "_" #type).run([](Builder& builder, TestData& data) { \
      Value* divisor = data.input(RandomRange(Type::type, 1, type_mask(Type::type))); \
      data.output(builder.build_##name(data.input(Type::type), divisor)); \
    }); \
    suite.diff_test(#name "_" #type "_imm").run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), RandomRange(Type::type, 1, type_mask(Type::type)).gen_const(builder))); \
    });

  #define div_mod(name) \
    div_mod_type(name, Int8); \
    div_mod_type(name, Int16); \
    div_mod_type(name, Int32); \
    div_mod_type(name, Int64);

  div_mod(div_u)
  div_mod(div_s)
  div_mod(mod_u)
  div_mod(mod_s)
}

void test_select(DiffTestSuite& suite) {
  #define select_type(type) \
    suite.diff_test("select_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_select( \
        data.input(Type::Bool), \
        data.input(Type::type), \
        data.input(Type::type) \
      )); \
    });
  
  select_type(Bool)
  select_type(Int8)
  select_type(Int16)
  select_type(Int32)
  select_type(Int64)
  select_type(Float32)
  select_type(Float64)
}

void test_resize(DiffTestSuite& suite) {
  #define resize_type(name, from_type, to_type) \
    suite.diff_test(#name "_" #from_type "_to_" #to_type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::from_type), Type::to_type)); \
    });
  
  #define resize(name) \
    resize_type(name, Bool, Int8) \
    resize_type(name, Bool, Int16) \
    resize_type(name, Bool, Int32) \
    resize_type(name, Bool, Int64) \
    \
    resize_type(name, Int8, Bool) \
    resize_type(name, Int8, Int16) \
    resize_type(name, Int8, Int32) \
    resize_type(name, Int8, Int64) \
    \
    resize_type(name, Int16, Bool) \
    resize_type(name, Int16, Int8) \
    resize_type(name, Int16, Int32) \
    resize_type(name, Int16, Int64) \
    \
    resize_type(name, Int32, Bool) \
    resize_type(name, Int32, Int8) \
    resize_type(name, Int32, Int16) \
    resize_type(name, Int32, Int64) \
    \
    resize_type(name, Int64, Bool) \
    resize_type(name, Int64, Int8) \
    resize_type(name, Int64, Int16) \
    resize_type(name, Int64, Int32)
  
  resize(resize_u)
  resize(resize_s)

  suite.diff_test("resize_u_to_bool_eq").run([](Builder& builder, TestData& data) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      Value* result = builder.build_resize_u(data.input(RandomRange(type, 0, 7)), Type::Bool);
      data.output(builder.build_eq(result, builder.build_const(Type::Bool, 0)));
      data.output(builder.build_eq(result, builder.build_const(Type::Bool, 1)));
      data.output(builder.build_eq(result, data.input(Type::Bool)));
    }
  });
}

static uint32_t test_call_default_void_slot = 0;
static uint64_t test_call_ptr_anchor = 0;

extern "C" __attribute__((preserve_none, noinline))
void test_call_must_tail_target(uint64_t* out) {
  *out = 42;
}

extern "C" __attribute__((preserve_none, noinline))
uint64_t test_call_preserve_none_target(uint64_t a, uint64_t b, uint64_t c) {
  return (a + b) ^ c;
}

extern "C" __attribute__((preserve_none, noinline))
uint64_t test_call_preserve_none_target_0() {
  return 0x9e3779b97f4a7c15ULL;
}

extern "C" __attribute__((preserve_none, noinline))
uint64_t test_call_preserve_none_target_1(uint64_t a) {
  return (a * 7) ^ 0x1234;
}

extern "C" __attribute__((preserve_none, noinline))
uint64_t test_call_preserve_none_target_4(uint64_t a,
                                          uint64_t b,
                                          uint64_t c,
                                          uint64_t d) {
  return (a + b) - (c ^ d);
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_target(uint64_t a, uint64_t b, uint64_t c) {
  return (a - b) + (c * 5);
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_target_0() {
  return 0x123456789abcdef0ULL;
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_target_1(uint64_t a) {
  return (a ^ 0x55aa55aa55aa55aaULL) + 17;
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_target_2(uint64_t a, uint64_t b) {
  return (a + (b << 1)) ^ 0x1020304050607080ULL;
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_target_4(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
  return (a ^ b) + (c ^ d);
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_mixed_types(bool b, uint8_t i8, uint16_t i16, uint32_t i32, void* ptr) {
  uint64_t bv = b ? 1 : 0;
  uint64_t pv = (uint64_t)(uintptr_t) ptr;
  return bv + (uint64_t) i8 + (uint64_t) i16 + (uint64_t) i32 + (pv & 0xff);
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_stack_args(uint64_t a, uint32_t b, uint64_t c, uint16_t d, uint64_t e, uint8_t f, uint32_t g, uint64_t h, uint8_t i) {
  uint64_t result = 0;
  for (uint64_t value : {a, (uint64_t) b, c, (uint64_t) d, e, (uint64_t) f, (uint64_t) g, h, (uint64_t) i}) {
    result = result * 31 + value;
  }
  return result;
}

extern "C" __attribute__((noinline))
uint64_t test_call_default_float_stack_args(double a, double b, double c, double d, double e, double f, double g, double h, double i, uint64_t j, float k) {
  uint64_t result = j;
  for (double value : {a, b, c, d, e, f, g, h, i}) {
    uint64_t bits = 0;
    memcpy(&bits, &value, sizeof(value));
    result = result * 31 + bits;
  }
  uint32_t bits = 0;
  memcpy(&bits, &k, sizeof(k));
  return result * 31 + bits;
}

extern "C" [[clang::preserve_none]] __attribute__((noinline))
uint64_t test_call_preserve_none_stack_args(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h, uint64_t i, uint64_t j, uint64_t k, uint64_t l, uint64_t m, uint64_t n) {
  uint64_t result = 0;
  for (uint64_t value : {a, b, c, d, e, f, g, h, i, j, k, l, m, n}) {
    result = result * 31 + value;
  }
  return result;
}

extern "C" __attribute__((noinline))
void* test_call_default_ptr_id(void* ptr) {
  return ptr;
}

extern "C" __attribute__((noinline))
void test_call_default_void_store(uint32_t* out, uint32_t a, uint32_t b) {
  *out = a + b + 1;
}

// Takes two separate pointer args: writes sum of their first int32s to out[0]
extern "C" __attribute__((noinline))
void test_call_two_ptr_args(uint32_t* out, uint32_t* a, uint32_t* b) {
  out[0] = *a + *b;
}

void test_freeze(DiffTestSuite& suite) {
  #define freeze_type(type) \
    suite.diff_test("freeze_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_freeze(data.input(Type::type))); \
    });

  freeze_type(Bool)
  freeze_type(Int8)
  freeze_type(Int16)
  freeze_type(Int32)
  freeze_type(Int64)

  // freeze(poison) - freeze(poison) == 0: freeze returns a fixed value, not a fresh one each use
  suite.diff_test("freeze_poison_shl_Int32").run([](Builder& builder, TestData& data) {
    Value* val = data.input(Type::Int32);
    Value* shift = data.input(RandomRange(Type::Int32, 32, type_mask(Type::Int32)));
    Value* frozen = builder.build_freeze(builder.build_shl(val, shift));
    data.output(builder.build_sub(frozen, frozen));
  });
}

void test_assume_const(DiffTestSuite& suite) {
  #define assume_const_type(type) \
    suite.diff_test("assume_const_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_assume_const(data.input(Type::type))); \
    });

  assume_const_type(Bool)
  assume_const_type(Int8)
  assume_const_type(Int16)
  assume_const_type(Int32)
  assume_const_type(Int64)
}

void test_alloca(DiffTestSuite& suite) {
  suite.diff_test("alloca_mixed_alignment").run([](Builder& builder, TestData& data) {
    Value* byte_ptr = builder.build_alloca(Type::Int8);
    Value* ptr = builder.build_alloca(Type::Int64);
    builder.build_store(byte_ptr, data.input(Type::Int8), AliasingGroup(0), 0);
    data.output(builder.build_load(byte_ptr, Type::Int8, LoadFlags::None, AliasingGroup(0), 0));
    data.output(builder.build_and(builder.build_bit_cast(ptr, Type::Int64), builder.build_const(Type::Int64, 7)));
  });

  for (Type type : {Type::Int32, Type::Int64, Type::Float32, Type::Float64}) {
    suite.diff_test(std::string("alloca_store_load_") + to_string(type)).run([=](Builder& builder, TestData& data) {
      Value* ptr = builder.build_alloca(type_size(type), type_size(type));
      Value* val = data.input(type);
      builder.build_store(ptr, val, AliasingGroup(0), 0);
      Value* loaded = builder.build_load(ptr, type, LoadFlags::None, AliasingGroup(0), 0);
      data.output(loaded);
    });
  }

  suite.diff_test("alloca_multiple_stores").run([](Builder& builder, TestData& data) {
    Value* ptr = builder.build_alloca(8, 8);
    Value* val1 = data.input(Type::Int32);
    Value* val2 = data.input(Type::Int32);
    builder.build_store(ptr, val1, AliasingGroup(0), 0);
    builder.build_store(ptr, val2, AliasingGroup(0), 0);
    Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(0), 0);
    data.output(loaded);
  });

  suite.diff_test("alloca_add_ptr_store_load_Int32").run([](Builder& builder, TestData& data) {
    Value* ptr = builder.build_alloca(16, 8);
    Value* ptr_off = builder.build_add_ptr(ptr, builder.build_const(Type::Int64, 4));
    Value* val = data.input(Type::Int32);
    builder.build_store(ptr_off, val, AliasingGroup(0), 0);
    Value* loaded = builder.build_load(ptr_off, Type::Int32, LoadFlags::None, AliasingGroup(0), 0);
    data.output(loaded);
  });
}

void test_cond_load_store(DiffTestSuite& suite) {
  #define cond_load_store_type(type) \
    suite.diff_test("cond_load_" #type).run([](Builder& builder, TestData& data) { \
      Value* ptr = builder.build_alloca(Type::type); \
      Value* enable = data.input(Type::Bool); \
      builder.build_store(ptr, data.input(Type::type), AliasingGroup(0), 0); \
      Value* loaded = builder.build_cond_load(ptr, enable, Type::type, LoadFlags::None, AliasingGroup(0), 0); \
      data.output(builder.build_select(enable, loaded, data.input(Type::type))); \
    }); \
    suite.diff_test("cond_store_" #type).run([](Builder& builder, TestData& data) { \
      Value* ptr = builder.build_alloca(Type::type); \
      builder.build_store(ptr, data.input(Type::type), AliasingGroup(0), 0); \
      builder.build_cond_store(ptr, data.input(Type::type), data.input(Type::Bool), StoreFlags::None, AliasingGroup(0), 0); \
      data.output(builder.build_load(ptr, Type::type, LoadFlags::None, AliasingGroup(0), 0)); \
    });

  cond_load_store_type(Bool)
  cond_load_store_type(Int8)
  cond_load_store_type(Int16)
  cond_load_store_type(Int32)
  cond_load_store_type(Int64)
  cond_load_store_type(Float32)
  cond_load_store_type(Float64)

  suite.diff_test("cond_load_store_disabled_null").run([](Builder& builder, TestData& data) {
    Value* null = builder.build_const(Type::Ptr, 0);
    Value* enable = data.input(RandomRange(Type::Bool, 0, 0));
    builder.build_cond_store(null, data.input(Type::Int64), enable, StoreFlags::None, AliasingGroup(0), 0);
    Value* loaded = builder.build_cond_load(null, enable, Type::Int64, LoadFlags::None, AliasingGroup(0), 0);
    data.output(builder.build_select(enable, loaded, data.input(Type::Int64)));
  });

  suite.diff_test("cond_store_between_load_and_store").run([](Builder& builder, TestData& data) {
    Value* ptr = builder.build_alloca(Type::Int32);
    builder.build_store(ptr, data.input(Type::Int32), AliasingGroup(-1), 0);
    Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(-1), 0);
    builder.build_cond_store(ptr, data.input(Type::Int32), data.input(Type::Bool), StoreFlags::None, AliasingGroup(-1), 0);
    builder.build_store(ptr, builder.build_add(loaded, data.input(Type::Int32)), AliasingGroup(-1), 0);
    data.output(builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(-1), 0));
  });
}

void test_intrinsics(DiffTestSuite& suite) {
  suite.diff_test("intrinsic_memset").aot(false).run([](Builder& builder, TestData& data) {
    Value* ptr = builder.build_alloca(8, 8);
    builder.build_call(Intrinsic::memset, Type::Void, {ptr, data.input(Type::Int8), builder.build_const(Type::Int64, 8)});
    data.output(builder.build_load(ptr, Type::Int64, LoadFlags::None, AliasingGroup(0), 0));
  });

  suite.diff_test("intrinsic_memcpy").aot(false).run([](Builder& builder, TestData& data) {
    Value* source = builder.build_alloca(8, 8);
    Value* dest = builder.build_alloca(8, 8);
    builder.build_store(source, data.input(Type::Int64), AliasingGroup(0), 0);
    builder.build_call(Intrinsic::memcpy, Type::Void, {dest, source, builder.build_const(Type::Int64, 8)});
    data.output(builder.build_load(dest, Type::Int64, LoadFlags::None, AliasingGroup(0), 0));
  });
}

void test_call(DiffTestSuite& suite) {
  suite.diff_test("call_must_tail").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    data.alloc_output(Type::Int64);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_must_tail_target);
    builder.build_call(callee, Type::Void, {builder.entry_arg(0)}, CallConv::PreserveNone, CallFlags::MustTail);
  });

  suite.diff_test("call_memory_update").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* old = data.input(RandomRange(Type::Int32, 0, 0));
    Value* ptr = builder.entry_arg(0);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_void_store);
    builder.build_call(callee, Type::Void, {ptr, old, old}, CallConv::Default);
    builder.build_store(ptr, builder.build_add(old, builder.build_const(Type::Int32, 1)), AliasingGroup(0), 0);
    data.output(builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(0), 0));
  });

  suite.diff_test("call_preserve_none").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* c = data.input(Type::Int64);

    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_preserve_none_target);
    Value* result = builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({a, b, c}),
      CallConv::PreserveNone
    );

    data.output(result);
  });

  suite.diff_test("call_preserve_none_0").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_preserve_none_target_0);
    Value* result = builder.build_call(callee, Type::Int64, std::vector<Value*>(), CallConv::PreserveNone);
    data.output(result);
  });

  suite.diff_test("call_preserve_none_1_smoke").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);

    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_preserve_none_target_1);
    builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({a}),
      CallConv::PreserveNone
    );
  });

  suite.diff_test("call_preserve_none_4_smoke").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* c = data.input(Type::Int64);
    Value* d = data.input(Type::Int64);

    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_preserve_none_target);
    builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({a, b, c, d}),
      CallConv::PreserveNone
    );
  });

  suite.diff_test("call_default").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* c = data.input(Type::Int64);

    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target);
    Value* result = builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({a, b, c}),
      CallConv::Default
    );

    data.output(result);
  });

  suite.diff_test("call_default_0").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target_0);
    Value* result = builder.build_call(callee, Type::Int64, std::vector<Value*>(), CallConv::Default);
    data.output(result);
  });

  suite.diff_test("call_default_1").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target_1);
    Value* result = builder.build_call(callee, Type::Int64, std::vector<Value*>({a}), CallConv::Default);
    data.output(result);
  });

  suite.diff_test("call_default_2").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target_2);
    Value* result = builder.build_call(callee, Type::Int64, std::vector<Value*>({a, b}), CallConv::Default);
    data.output(result);
  });

  suite.diff_test("call_default_4").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* c = data.input(Type::Int64);
    Value* d = data.input(Type::Int64);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target_4);
    Value* result = builder.build_call(callee, Type::Int64, std::vector<Value*>({a, b, c, d}), CallConv::Default);
    data.output(result);
  });

  suite.diff_test("call_default_mixed_types").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* b = data.input(Type::Bool);
    Value* i8 = data.input(Type::Int8);
    Value* i16 = data.input(Type::Int16);
    Value* i32 = data.input(Type::Int32);
    Value* ptr = builder.build_const(Type::Ptr, (uint64_t)(void*) &test_call_ptr_anchor);

    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_mixed_types);
    Value* result = builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({b, i8, i16, i32, ptr}),
      CallConv::Default
    );
    data.output(result);
  });

  suite.diff_test("call_default_stack_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    std::vector<Value*> args;
    for (Type type : {Type::Int64, Type::Int32, Type::Int64, Type::Int16, Type::Int64, Type::Int8, Type::Int32, Type::Int64, Type::Int8}) {
      args.push_back(data.input(type));
    }
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_stack_args);
    data.output(builder.build_call(callee, Type::Int64, args, CallConv::Default));
  });

  suite.diff_test("call_default_stack_args_spill").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    std::vector<Value*> live;
    for (size_t it = 0; it < 24; it++) {
      live.push_back(builder.build_mul(data.input(Type::Int64), builder.build_const(Type::Int64, 2 * it + 3)));
    }
    Value* alloca = builder.build_alloca(8, 8);
    builder.build_store(alloca, live[0], AliasingGroup(0), 0);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_stack_args);
    for (size_t call = 0; call < 2; call++) {
      std::vector<Value*> args;
      for (Type type : {Type::Int64, Type::Int32, Type::Int64, Type::Int16, Type::Int64, Type::Int8, Type::Int32, Type::Int64, Type::Int8}) {
        args.push_back(builder.build_resize_x(live[args.size() + 9 * call], type));
      }
      data.output(builder.build_call(callee, Type::Int64, args, CallConv::Default));
    }
    for (Value* value : live) {
      data.output(value);
    }
    data.output(builder.build_load(alloca, Type::Int64, LoadFlags::None, AliasingGroup(0), 0));
  });

  suite.diff_test("call_default_float_stack_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    std::vector<Value*> args;
    for (size_t it = 0; it < 9; it++) {
      args.push_back(data.input(Type::Float64));
    }
    args.push_back(data.input(Type::Int64));
    args.push_back(data.input(Type::Float32));
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_float_stack_args);
    data.output(builder.build_call(callee, Type::Int64, args, CallConv::Default));
  });

  suite.diff_test("call_preserve_none_stack_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    std::vector<Value*> args;
    for (size_t it = 0; it < 14; it++) {
      args.push_back(data.input(Type::Int64));
    }
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_preserve_none_stack_args);
    data.output(builder.build_call(callee, Type::Int64, args, CallConv::PreserveNone));
  });

  suite.diff_test("call_default_extends_small_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* value = builder.build_mul(a, b);
    Value* ptr = builder.build_const(Type::Ptr, (uint64_t)(void*) &test_call_ptr_anchor);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_mixed_types);
    data.output(builder.build_call(
      callee,
      Type::Int64,
      std::vector<Value*>({
        builder.build_eq(a, b),
        builder.build_resize_x(value, Type::Int8),
        builder.build_resize_x(value, Type::Int16),
        builder.build_resize_x(value, Type::Int32),
        ptr
      }),
      CallConv::Default
    ));
  });

  suite.diff_test("call_default_ptr_ret").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* ptr = builder.build_const(Type::Ptr, (uint64_t)(void*) &test_call_ptr_anchor);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_ptr_id);
    Value* result = builder.build_call(
      callee,
      Type::Ptr,
      std::vector<Value*>({ptr}),
      CallConv::Default
    );
    data.output(result);
  });

  // Two consecutive calls where the second call takes args from the results/inputs
  // of the first — exercises the parallel-move problem in call argument setup.
  suite.diff_test("call_default_two_calls_two_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* callee2 = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target_2);
    Value* r1 = builder.build_call(callee2, Type::Int64, std::vector<Value*>({a, b}), CallConv::Default);
    // Second call: pass r1 and a — a was live across the first call
    Value* r2 = builder.build_call(callee2, Type::Int64, std::vector<Value*>({r1, a}), CallConv::Default);
    data.output(r2);
  });

  // Section with two entry-like ptr args (simulate genext scenario):
  // call a function passing both ptr args as arguments.
  suite.diff_test("call_default_two_ptr_entry_args").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* a = data.input(Type::Int64);
    Value* b = data.input(Type::Int64);
    Value* c = data.input(Type::Int64);
    Value* callee3 = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_target);
    // First call uses a and b, second uses b and c — b must survive the first call
    Value* r1 = builder.build_call(callee3, Type::Int64, std::vector<Value*>({a, b, c}), CallConv::Default);
    Value* r2 = builder.build_call(callee3, Type::Int64, std::vector<Value*>({b, c, r1}), CallConv::Default);
    data.output(r2);
  });

  suite.diff_test("call_default_void_ret").aot(false).interpreter(false).run([](Builder& builder, TestData& data) {
    Value* out_ptr = builder.build_const(Type::Ptr, (uint64_t)(void*) &test_call_default_void_slot);
    Value* a = data.input(Type::Int32);
    Value* b = data.input(Type::Int32);
    Value* callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_default_void_store);

    builder.build_call(
      callee,
      Type::Void,
      std::vector<Value*>({out_ptr, a, b}),
      CallConv::Default
    );

    Value* observed = builder.build_load(out_ptr, Type::Int32, LoadFlags::None, AliasingGroup(0), 0);
    data.output(observed);
  });
}

template <typename F>
__attribute__((noinline)) F test_call_fp_default(uint64_t i, float a, double b) {
  return (F) i + (F) a + (F) b;
}

template <typename F>
__attribute__((preserve_none, noinline)) F test_call_fp_preserve_none(uint64_t i, float a, double b) {
  return (F) i + (F) a + (F) b;
}

template <typename F>
void test_call_fp(DiffTestSuite& suite, Type type) {
  for (CallConv call_conv : {CallConv::Default, CallConv::PreserveNone}) {
    std::ostringstream name;
    name << "call_fp_" << type;
    if (call_conv == CallConv::Default) {
      name << "_default";
    } else {
      name << "_preserve_none";
    }

    suite.diff_test(name.str()).aot(false).interpreter(false).run([=](Builder& builder, TestData& data) {
      Value* i = data.input(RandomRange(Type::Int64, 0, 100));
      Value* a = data.input(Type::Float32);
      Value* b = data.input(Type::Float64);

      Value* callee;
      if (call_conv == CallConv::Default) {
        callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_fp_default<F>);
      } else {
        callee = builder.build_const(Type::Ptr, (uint64_t)(void*) test_call_fp_preserve_none<F>);
      }
      Value* first = builder.build_call(callee, type, {i, a, b}, call_conv);
      Value* second = builder.build_call(callee, type, {i, a, b}, call_conv);

      data.output(first);
      data.output(second);
      data.output(i);
      data.output(a);
      data.output(b);
    });
  }
}

void test_binop_f(DiffTestSuite& suite) {
  for (Type type : {Type::Float32, Type::Float64}) {
    suite.diff_test(std::string("float_spills_") + to_string(type)).aot(false).run([type](Builder& builder, TestData& data) {
      std::vector<Value*> values;
      for (size_t index = 0; index < 17; index++) {
        values.push_back(data.input(type));
      }
      for (Value* value : values) {
        data.output(value);
      }
    });

    suite.diff_test(std::string("mixed_register_classes_") + to_string(type)).run([type](Builder& builder, TestData& data) {
      std::vector<Value*> floats;
      std::vector<Value*> integers;
      for (size_t index = 0; index < 8; index++) {
        floats.push_back(data.input(type));
        integers.push_back(data.input(Type::Int64));
      }
      for (size_t index = 0; index < floats.size(); index++) {
        data.output(floats[index]);
        data.output(integers[index]);
      }
    });
  }

  #define binop_f_type(name, type) \
    suite.diff_test(#name "_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), data.input(Type::type))); \
    }); \
    suite.diff_test(#name "_" #type "_imm").run([](Builder& builder, TestData& data) { \
      data.output(builder.build_##name(data.input(Type::type), RandomRange(Type::type).gen_const(builder))); \
    });
  
  #define binop_f(name) \
    binop_f_type(name, Float32) \
    binop_f_type(name, Float64)
  
  binop_f(add_f)
  binop_f(sub_f)
  binop_f(mul_f)
  binop_f(div_f)
  
  binop_f(lt_f_u)
  binop_f(lt_f_o)
}

void test_convert_f(DiffTestSuite& suite) {
  #define resize_f_type(from_type, to_type) \
    suite.diff_test("resize_f_" #from_type "_to_" #to_type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_resize_f(data.input(Type::from_type), Type::to_type)); \
    });

  resize_f_type(Float32, Float64)
  resize_f_type(Float64, Float32)

  #undef resize_f_type

  #define int_to_float_s_type(from_type, to_type) \
    suite.diff_test("int_to_float_s_" #from_type "_to_" #to_type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_int_to_float_s(data.input(Type::from_type), Type::to_type)); \
    });

  int_to_float_s_type(Int8, Float32)
  int_to_float_s_type(Int8, Float64)
  int_to_float_s_type(Int16, Float32)
  int_to_float_s_type(Int16, Float64)
  int_to_float_s_type(Int32, Float32)
  int_to_float_s_type(Int32, Float64)
  int_to_float_s_type(Int64, Float32)
  int_to_float_s_type(Int64, Float64)

  #undef int_to_float_s_type

  #define float_to_int_s_type(from_type, to_type, max_safe) \
    suite.diff_test("float_to_int_s_" #from_type "_to_" #to_type).run([](Builder& builder, TestData& data) { \
      Value* i = data.input(RandomRange(Type::to_type, 0, max_safe)); \
      Value* f = builder.build_int_to_float_s(i, Type::from_type); \
      data.output(builder.build_float_to_int_s(f, Type::to_type)); \
    });

  float_to_int_s_type(Float32, Int8, 100)
  float_to_int_s_type(Float32, Int16, 20000)
  float_to_int_s_type(Float32, Int32, 1000000000)
  float_to_int_s_type(Float32, Int64, 1000000000)
  float_to_int_s_type(Float64, Int8, 100)
  float_to_int_s_type(Float64, Int16, 20000)
  float_to_int_s_type(Float64, Int32, 1000000000)
  float_to_int_s_type(Float64, Int64, 1000000000000000000ULL)

  #undef float_to_int_s_type
}

template<Type result_type>
void ptr_to_int_outputs(Builder& builder, TestData& data, RandomRange range) {
  Value* result = builder.build_resize_u(builder.build_bit_cast(data.input(range), Type::Int64), result_type);
  data.output(result);
  if (result_type != Type::Int64) {
    data.output(builder.build_resize_u(result, Type::Int64));
  }
}

template<Type result_type>
void ptr_to_int_inputs(Builder& builder, TestData& data) {
  ptr_to_int_outputs<result_type>(builder, data, RandomRange(Type::Ptr));
  for (uint64_t bits : {0ULL, 0x80ULL, 0x8000ULL, 0x80000000ULL,
                        0x8000000000000000ULL, 0xffffffffffffffffULL,
                        0xfedcba9876543280ULL}) {
    ptr_to_int_outputs<result_type>(builder, data, RandomRange(Type::Ptr, bits, bits));
  }
}

void test_ptr_to_int(DiffTestSuite& suite) {
  suite.diff_test("ptr_to_int_Int8").run(ptr_to_int_inputs<Type::Int8>);
  suite.diff_test("ptr_to_int_Int16").run(ptr_to_int_inputs<Type::Int16>);
  suite.diff_test("ptr_to_int_Int32").run(ptr_to_int_inputs<Type::Int32>);
  suite.diff_test("ptr_to_int_Int64").run(ptr_to_int_inputs<Type::Int64>);
}

template<Type type>
void clz_inputs(Builder& builder, TestData& data) {
  data.output(builder.build_clz(data.input(type)));
  data.output(builder.build_clz(data.input(RandomRange(type, 0, 0))));
  data.output(builder.build_clz(data.input(RandomRange(type, type_mask(type), type_mask(type)))));
  for (size_t bit = 0; bit < type_width(type); bit++) {
    uint64_t value = uint64_t(1) << bit;
    data.output(builder.build_clz(data.input(RandomRange(type, value, value))));
    data.output(builder.build_clz(data.input(RandomRange(type, value - 1, value - 1))));
    data.output(builder.build_clz(data.input(RandomRange(type, value + 1, value + 1))));
  }
  if (type != Type::Int64) {
    Value* wide = data.input(Type::Int64);
    data.output(builder.build_clz(builder.build_resize_x(wide, type)));
  }
}

void test_clz(DiffTestSuite& suite) {
  suite.diff_test("clz_Int8").run(clz_inputs<Type::Int8>);
  suite.diff_test("clz_Int16").run(clz_inputs<Type::Int16>);
  suite.diff_test("clz_Int32").run(clz_inputs<Type::Int32>);
  suite.diff_test("clz_Int64").run(clz_inputs<Type::Int64>);
}

void test_popcount(DiffTestSuite& suite) {
  #define popcount_type(type) \
    suite.diff_test("popcount_" #type).run([](Builder& builder, TestData& data) { \
      data.output(builder.build_popcount(data.input(Type::type))); \
    });

  popcount_type(Int8)
  popcount_type(Int16)
  popcount_type(Int32)
  popcount_type(Int64)
}

void test_bit_reverse(DiffTestSuite& suite) {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    suite.diff_test(std::string("bit_reverse_") + to_string(type)).run([type](Builder& builder, TestData& data) {
      data.output(builder.build_bit_reverse(data.input(type)));
    });
  }
}

int main(int argc, char** argv) {
  LLVMCodeGen::initilize_llvm_jit();

  DiffTestSuite suite("tests/output/test_insts", argc, argv);

  suite.test("mul_high_u_semantics").run(mul_high_u_semantics);
  suite.diff_test("mul_high_u_boundaries").run(mul_high_u_boundaries);

  test_binop(suite);
  test_shift(suite);
  test_div_mod(suite);
  test_select(suite);
  test_resize(suite);
  test_freeze(suite);
  test_assume_const(suite);
  test_alloca(suite);
  test_cond_load_store(suite);
  test_intrinsics(suite);
  test_call(suite);
  test_call_fp<float>(suite, Type::Float32);
  test_call_fp<double>(suite, Type::Float64);
  test_binop_f(suite);
  test_convert_f(suite);
  test_ptr_to_int(suite);
  test_clz(suite);
  test_popcount(suite);
  test_bit_reverse(suite);
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    suite.test(std::string("rotate_poison_") + to_string(type)).run([type]() {
      using Bits = Interpreter::Bits;
      Bits value = Bits::constant(type, 1);
      uint64_t width = type_width(type);
      for (uint64_t amount : {width, width + 1, type_mask(type)}) {
        Bits count = Bits::constant(type, amount);
        unittest_assert(value.rot_l(count).is_poison);
        unittest_assert(value.rot_r(count).is_poison);
      }
      Bits poison = Bits::poison(type);
      unittest_assert(poison.rot_l(value).is_poison && value.rot_l(poison).is_poison);
      unittest_assert(poison.rot_r(value).is_poison && value.rot_r(poison).is_poison);
    });
    suite.diff_test(std::string("rotate_") + to_string(type)).run([type](Builder& builder, TestData& data) {
      Value* value = data.input(type);
      Value* count = data.input(RandomRange(type, 0, type_width(type) - 1));
      data.output(builder.build_rot_l(value, count));
      data.output(builder.build_rot_r(value, count));
      size_t width = type_width(type);
      for (uint64_t amount : {uint64_t(0), uint64_t(1), width - 1}) {
        Value* immediate = builder.build_const(type, amount & type_mask(type));
        data.output(builder.build_rot_l(value, immediate));
        data.output(builder.build_rot_r(value, immediate));
      }
    });
  }

  return suite.finish();
}
