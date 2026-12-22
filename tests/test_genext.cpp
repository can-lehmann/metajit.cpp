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

using namespace metajit;
using namespace metajit::test;

void promoted_arithmetic_guard(Builder& builder, TraceTestData& data) {
  Value* value = data.input(RandomRange(Type::Int32));
  Value* promoted = builder.build_promote(value);
  data.output(builder.build_add(promoted, builder.build_const(Type::Int32, 4)));
}

void folded_branch_guard(Builder& builder, TraceTestData& data) {
  Value* x = data.input(RandomRange(Type::Int32));
  Value* cond = builder.build_eq(x, x);
  Block* true_block = builder.build_block();
  Block* false_block = builder.build_block();
  builder.build_branch(cond, true_block, false_block);
  builder.move_to_end(true_block);
  data.output(x);
  builder.build_exit();
  builder.move_to_end(false_block);
  data.output(builder.build_const(Type::Int32, 123));
  builder.build_exit();
}

void shared_promotion_exits(Builder& builder, TraceTestData& data) {
  Value* x = builder.build_promote(data.input(RandomRange(Type::Int32, 0, 3)));
  Value* y = data.input(RandomRange(Type::Int32, 0, 3));
  y = builder.build_promote(builder.build_add(y, builder.build_const(Type::Int32, 1)));
  Value* z = builder.build_promote(data.input(RandomRange(Type::Int32, 0, 3)));
  data.output(builder.build_add(builder.build_add(x, y), z));
}

void shared_branch_exit(Builder& builder, TraceTestData& data) {
  Value* cond = data.input(RandomRange(Type::Bool));
  Value* x = data.input(RandomRange(Type::Int32, 0, 3));
  data.keep(x);
  Block* true_block = builder.build_block();
  Block* false_block = builder.build_block();
  builder.build_branch(cond, true_block, false_block);
  builder.move_to_end(true_block);
  data.output(builder.build_add(builder.build_promote(x), builder.build_const(Type::Int32, 10)));
  builder.build_exit();
  builder.move_to_end(false_block);
  data.output(builder.build_add(builder.build_promote(x), builder.build_const(Type::Int32, 20)));
  builder.build_exit();
}

void shared_promotion_branch_exit(Builder& builder, TraceTestData& data) {
  Value* x = builder.build_promote(data.input(RandomRange(Type::Int32, 0, 3)));
  Value* cond = data.input(RandomRange(Type::Bool));
  Block* true_block = builder.build_block();
  Block* false_block = builder.build_block();
  builder.build_branch(cond, true_block, false_block);
  builder.move_to_end(true_block);
  data.output(builder.build_add(x, builder.build_const(Type::Int32, 10)));
  builder.build_exit();
  builder.move_to_end(false_block);
  data.output(builder.build_add(x, builder.build_const(Type::Int32, 20)));
  builder.build_exit();
}

void store_separates_exits(Builder& builder, TraceTestData& data) {
  Value* x = builder.build_promote(data.input(RandomRange(Type::Int32, 0, 3)));
  size_t offset = data.alloc_output(Type::Int32);
  Value* ptr = builder.entry_arg(0);
  Value* old = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(0), offset);
  Value* increment = builder.build_add(x, builder.build_const(Type::Int32, 1));
  builder.build_store(ptr, builder.build_add(old, increment), AliasingGroup(0), offset);
  Value* y = builder.build_promote(data.input(RandomRange(Type::Int32, 0, 3)));
  data.output(y);
}

void captured_constant_block_argument(Builder& builder, TraceTestData& data) {
  Value* x = data.static_input(RandomRange(Type::Int32, 0, 10));
  Value* value = builder.build_add(x, builder.build_const(Type::Int32, 1));
  Block* continuation = builder.build_block({Type::Int32});
  builder.build_jump(continuation, {value});
  builder.move_to_end(continuation);
  data.keep(builder.build_const(Type::Int32, 0));
  Value* cond = data.input(RandomRange(Type::Bool));
  Block* yes = builder.build_block();
  Block* no = builder.build_block();
  builder.build_branch(cond, yes, no);
  builder.move_to_end(yes);
  Value* result = builder.build_add(continuation->arg(0), builder.build_const(Type::Int32, 1));
  data.output(result);
  builder.build_exit();
  builder.move_to_end(no);
  data.output(builder.build_add(continuation->arg(0), builder.build_const(Type::Int32, 2)));
  builder.build_exit();
}

void static_select_omitted_arm(Builder& builder, TraceTestData& data) {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64, Type::Ptr, Type::Float32, Type::Float64}) {
    for (uint64_t condition : {0, 1}) {
      Value* cond = data.static_input(RandomRange(Type::Bool, condition, condition));
      Value* yes = builder.build_freeze(data.input(RandomRange(type)));
      Value* no = builder.build_freeze(data.input(RandomRange(type)));
      data.output(builder.build_select(cond, yes, no));
    }
  }
}

void dynamic_rotates(Builder& builder, TraceTestData& data) {
  Value* value = data.input(RandomRange(Type::Int32));
  Value* count = data.input(RandomRange(Type::Int32, 0, 31));
  data.output(builder.build_rot_l(value, count));
  data.output(builder.build_rot_r(value, count));
}

void mul_high_u_promoted(Builder& builder, TraceTestData& data) {
  Value* a = data.static_input(RandomRange(Type::Int64));
  Value* b = data.input(RandomRange(Type::Int64));
  data.output(builder.build_mul_high_u(a, a));
  data.output(builder.build_mul_high_u(a, b));
  data.output(builder.build_mul_high_u(b, b));
}

int main(int argc, char** argv) {
  LLVMCodeGen::initilize_llvm_jit();

  GenExtTestSuite suite("tests/output/test_genext", argc, argv);

  for (size_t mode = 0; mode < 4; mode++) {
    bool record_replay = mode & 1;
    suite.set_record_replay(record_replay);
    suite.set_x86_genext(mode & 2);

    suite.gen_ext_test("loop").run([](Builder& builder, TraceTestData& data) {
      Value* limit = builder.build_add(
        data.static_input(RandomRange(Type::Int32, 0, 4)),
        data.input(RandomRange(Type::Int32, 0, 4))
      );
      Block* header = builder.build_block({Type::Int32, Type::Int32});
      Block* body = builder.build_block();
      Block* end = builder.build_block();
      Value* zero = builder.build_const(Type::Int32, 0);
      builder.build_jump(header, {zero, zero});

      builder.move_to_end(header);
      builder.build_branch(builder.build_lt_u(header->arg(0), limit), body, end);

      builder.move_to_end(body);
      data.keep(header->arg(0));
      builder.build_jump(header, {
        builder.build_add(header->arg(0), builder.build_const(Type::Int32, 1)),
        builder.build_add(header->arg(1), data.input(RandomRange(Type::Int32)))
      });

      builder.move_to_end(end);
      data.output(header->arg(0));
      data.output(header->arg(1));
    });

    suite.gen_ext_test("intrinsic_memset_memcpy").samples(2, 4).run([](Builder& builder, TraceTestData& data) {
      Value* ptr = builder.build_alloca(8, 8);
      Value* value = data.input(Type::Int8);
      builder.build_call(
        Intrinsic::memset,
        Type::Void,
        std::vector<Value*>({ptr, value, builder.build_const(Type::Int64, 8)})
      );
      Value* dest = builder.build_alloca(8, 8);
      builder.build_call(Intrinsic::memcpy, Type::Void, {dest, ptr, builder.build_const(Type::Int64, 8)});
      data.output(builder.build_load(dest, Type::Int64, LoadFlags::None, AliasingGroup(0), 0));
    });

    suite.gen_ext_test("record_tape_alloca").samples(1, 1).run([](Builder& builder, TraceTestData& data) {
      Value* ptr = builder.build_alloca(Type::Int32);
      builder.build_store(ptr, builder.build_const(Type::Int32, 7), AliasingGroup(1), 0);
      Value* value = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(1), 0);
      builder.build_store(builder.entry_arg(0), value, AliasingGroup(2), data.alloc_output(Type::Int32));

      RecordTape::Config config;
      config.add_all_groups(builder.section());
      unittest_assert(config.has(1));
      config.remove_allocas(builder.section());
      unittest_assert(!config.has(1));
      unittest_assert(config.has(2));
    });

    suite.gen_ext_test("record_tape_shared_alloca_group").samples(1, 1).run([](Builder& builder, TraceTestData& data) {
      Value* ptr = builder.build_alloca(Type::Int32);
      builder.build_store(ptr, builder.build_const(Type::Int32, 7), AliasingGroup(1), 0);
      Value* value = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(1), 0);
      builder.build_store(builder.entry_arg(0), value, AliasingGroup(1), data.alloc_output(Type::Int32));

      RecordTape::Config config;
      config.add_all_groups(builder.section());
      config.remove_allocas(builder.section());
      unittest_assert(config.has(1));
    });

    suite.gen_ext_test("record_tape_alloca_calls").samples(1, 1).run([](Builder& builder, TraceTestData& data) {
      Value* ptr = builder.build_alloca(Type::Int32);
      Value* byte = builder.build_const(Type::Int8, 7);
      Value* size = builder.build_const(Type::Int64, 4);
      builder.build_call(Intrinsic::memset, Type::Void, {ptr, byte, size}, CallConv::Default, CallFlags::None, 1);
      Value* value = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(1), 0);
      builder.build_store(builder.entry_arg(0), value, AliasingGroup(2), data.alloc_output(Type::Int32));

      static const uint32_t source = 11;
      Value* source_ptr = builder.build_const(Type::Ptr, reinterpret_cast<uintptr_t>(&source));
      Value* dest = builder.build_alloca(Type::Int32);
      builder.build_call(Intrinsic::memcpy, Type::Void, {dest, source_ptr, size}, CallConv::Default, CallFlags::None, 3);
      Value* copied = builder.build_load(dest, Type::Int32, LoadFlags::None, AliasingGroup(3), 0);
      builder.build_store(builder.entry_arg(0), copied, AliasingGroup(2), data.alloc_output(Type::Int32));

      RecordTape::Config config;
      config.add_all_groups(builder.section());
      unittest_assert(config.has(1));
      config.remove_allocas(builder.section());
      unittest_assert(!config.has(1));
      unittest_assert(config.has(3));
    });

    suite.gen_ext_test("record_tape_alloca_call_flags").samples(1, 0).run([](Builder& builder, TraceTestData& data) {
      auto is_nonnull = +[](const uint32_t* ptr) -> uint32_t { return ptr != nullptr; };
      Value* callee = builder.build_const(Type::Ptr, reinterpret_cast<uintptr_t>(is_nonnull));
      Value* value = builder.build_const(Type::Int32, 7);

      Value* readonly = builder.build_alloca(Type::Int32);
      builder.build_store(readonly, value, AliasingGroup(1), 0);
      data.output(builder.build_call(callee, Type::Int32, {readonly}, CallConv::Default, CallFlags::NoEscape | CallFlags::ArgsReadOnly));

      Value* unannotated = builder.build_alloca(Type::Int32);
      builder.build_store(unannotated, value, AliasingGroup(2), 0);
      data.output(builder.build_call(callee, Type::Int32, {unannotated}, CallConv::Default, CallFlags::None));

      RecordTape::Config config;
      config.add_all_groups(builder.section());
      unittest_assert(config.has(1));
      unittest_assert(config.has(2));
      config.remove_allocas(builder.section());
      unittest_assert(!config.has(1));
      unittest_assert(config.has(2));
    });

    suite.gen_ext_test("static_select_omitted_arm").samples(2, 4).run(static_select_omitted_arm);
    suite.gen_ext_test("dynamic_rotates").samples(4, 16).run(dynamic_rotates);
    suite.gen_ext_test("mul_high_u_promoted").samples(4, 16).run(mul_high_u_promoted);

    suite.gen_ext_test("captured_constant_block_argument").run(captured_constant_block_argument);

    suite.gen_ext_test("promoted_arithmetic_guard").run(promoted_arithmetic_guard);
    suite.gen_ext_test("folded_branch_guard").guards(0, 0).run(folded_branch_guard);
    suite.gen_ext_test("shared_promotion_exits").guards(3, 1).run(shared_promotion_exits);
    suite.gen_ext_test("shared_branch_exit").guards(2, 1).run(shared_branch_exit);
    suite.gen_ext_test("shared_promotion_branch_exit").guards(2, 1).run(shared_promotion_branch_exit);
    suite.gen_ext_test("store_separates_exits").guards(2, 2).run(store_separates_exits);

    suite.gen_ext_test("add_promoted").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.static_input(RandomRange(Type::Int32));  // promoted
      Value* y = data.input(RandomRange(Type::Int32));         // dynamic
      Value* result = builder.build_add(x, y);
      data.output(result);
    });

    suite.gen_ext_test("mul_add_promoted").run([](Builder& builder, TraceTestData& data) {
      Value* a = data.static_input(RandomRange(Type::Int32));  // promoted
      Value* b = data.static_input(RandomRange(Type::Int32));  // promoted
      Value* c = data.input(RandomRange(Type::Int32));         // dynamic
      Value* mul = builder.build_mul(a, b);
      Value* result = builder.build_add(mul, c);
      data.output(result);
    });

    suite.gen_ext_test("add_dynamic").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Int32));
      Value* y = data.input(RandomRange(Type::Int32));
      Value* result = builder.build_add(x, y);
      data.output(result);
    });

    suite.gen_ext_test("bug_poison").samples(4, 16).run([](Builder& builder, TraceTestData& data) {
      Value* input = data.input(RandomRange(Type::Int64));
      // quadratic reciprocity
      Value* prime = builder.build_const(Type::Int64, 1000000007ULL);
      Value* residue = builder.build_mod_u(input, prime);
      Value* square = builder.build_mod_u(builder.build_mul(residue, residue), prime);
      Value* equals_five = builder.build_eq(square, builder.build_const(Type::Int64, 5));
      Value* cond = builder.build_eq(equals_five, builder.build_const(Type::Bool, 0));
      Value* shl2 = builder.build_shl(builder.build_const(Type::Int32, 0), builder.build_const(Type::Int32, 32));
      Value* final_select = builder.build_select(cond, builder.build_const(Type::Int32, 0), shl2);
      data.output(final_select);
    });

    suite.gen_ext_test("bug_promote_ptr").run([](Builder& builder, TraceTestData& data) {
      // This test should trigger the bug where Promote on a pointer type
      // generates invalid LLVM IR (zext ptr instead of ptrtoint)
      Value* ptr = data.static_input(RandomRange(Type::Ptr));  // promoted pointer
      Value* offset = data.input(RandomRange(Type::Int64));    // dynamic offset
      Value* result = builder.build_add_ptr(ptr, offset);
      data.output(result);
    });

    suite.gen_ext_test("promote_guard_abort").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Int32));
      x = builder.build_promote(x);
      data.output(x);
    });

    suite.gen_ext_test("branch_guard").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Bool));

      Block* true_block = builder.build_block();
      Block* false_block = builder.build_block();

      builder.build_branch(x, true_block, false_block);

      builder.move_to_end(true_block);
      data.output(builder.build_const(Type::Int32, 123));
      builder.build_exit();

      builder.move_to_end(false_block);
      data.output(builder.build_const(Type::Int32, 456));
      builder.build_exit();
    });

    suite.gen_ext_test("static_branch_guard").run([](Builder& builder, TraceTestData& data) {
      Value* cond = data.static_input(RandomRange(Type::Bool));

      Block* true_block = builder.build_block();
      Block* false_block = builder.build_block();

      builder.build_branch(cond, true_block, false_block);

      builder.move_to_end(true_block);
      data.output(builder.build_const(Type::Int32, 123));
      builder.build_exit();

      builder.move_to_end(false_block);
      data.output(builder.build_const(Type::Int32, 456));
      builder.build_exit();
    });

    suite.gen_ext_test("static_promote_guard").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.static_input(RandomRange(Type::Int32));

      Block* cont_block = builder.build_block({Type::Int32});
      builder.build_jump(cont_block, {x});

      builder.move_to_end(cont_block);
      Value* promoted = builder.build_promote(cont_block->arg(0));
      data.output(promoted);
    });

    suite.gen_ext_test("bug_reentry_captures_dead_value").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Int32));
      data.keep(builder.build_const(Type::Int32, 0));
      Value* cond = data.static_input(RandomRange(Type::Bool));
      data.keep(cond);
      Value* result = builder.build_select(cond, builder.build_const(Type::Int32, 0), x);
      data.output(result);
    });

    suite.gen_ext_test("bug_reentry_captures_alloca").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Int32));
      Value* ptr = builder.build_alloca(Type::Int32);
      builder.build_store(ptr, x, AliasingGroup(-1), 0);
      Value* cond = data.static_input(RandomRange(Type::Bool));
      data.keep(cond);
      Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(-1), 0);
      data.output(loaded);
    });

    suite.gen_ext_test("promote_twice").run([](Builder& builder, TraceTestData& data) {
      Value* x = data.input(RandomRange(Type::Int32, 0, 3));
      x = builder.build_promote(x);
      data.output(x);
      Value* y = data.input(RandomRange(Type::Int32, 0, 3));
      y = builder.build_promote(y);
      data.output(y);
    });

    suite.gen_ext_test("loop_many_loads").samples(2, 1).run([](Builder& builder, TraceTestData& data) {
      Block* header = builder.build_block({Type::Int32, Type::Int64});
      Block* body = builder.build_block();
      Block* end = builder.build_block();
      builder.build_jump(header, {
        builder.build_const(Type::Int32, 0),
        builder.build_const(Type::Int64, 0)
      });

      builder.move_to_end(header);
      Value* index = header->arg(0);
      Value* sum = header->arg(1);
      Value* limit = builder.build_const(Type::Int32, 256);
      builder.build_branch(builder.build_lt_u(index, limit), body, end);

      builder.move_to_end(body);
      Value* value = data.static_input(RandomRange(Type::Int64, 1, 1024));
      builder.build_jump(header, {
        builder.build_add(index, builder.build_const(Type::Int32, 1)),
        builder.build_add(sum, value)
      });

      builder.move_to_end(end);
      data.output(sum);
    });
  }

  return suite.finish();
}
