// Copyright 2026 Can Joshua Lehmann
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

#include <set>

#include "../osr.hpp"
#include "../../unittest.cpp/unittest.hpp"

using namespace metajit;

using Fn = void(* [[clang::preserve_none]])(uint8_t*);

int main(int argc, char** argv) {
  unittest::Suite suite(argc, argv);

  unittest::Test("reentry_point_records").suite(suite).run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder b(&section);
    b.move_to_end(b.build_block({Type::Ptr}));
    Value* state = b.entry_arg(0);
    Value* x = b.build_load(state, Type::Int32, LoadFlags::None, AliasingGroup(1), 0);
    Value* y = b.build_load(state, Type::Int32, LoadFlags::None, AliasingGroup(2), 4);
    ReentryPointInst* reentry_point = b.build_reentry_point(3, 7);
    reentry_point->set_arg(0, x);
    reentry_point->set_arg(1, y);
    reentry_point->set_arg(2, state);
    Value* sum = b.build_add(x, y);
    b.build_store(state, sum, AliasingGroup(3), 8);
    b.build_exit();
    section.set_ordering(BlockOrdering::Topological);
    unittest_assert(!section.verify(std::cerr));

    SymbolMap symbols;
    X86CodeGen codegen(&section, {Reg::phys(12)}, X86CodeGen::Mode::JIT, symbols);
    CodeHeap heap;
    Fn fn = (Fn) codegen.deploy(heap);

    alignas(8) uint32_t mem[3] = {20, 22, 0};
    fn((uint8_t*) mem);
    unittest_assert(mem[2] == 42);

    unittest_assert(codegen.reentry_points().size() == 1);
    const X86CodeGen::ReentryPointRecord& record = codegen.reentry_points()[0];
    unittest_assert(record.inst == reentry_point);
    unittest_assert(record.inst->id() == 7);
    unittest_assert(record.arg_offsets.size() == 3);
    std::set<size_t> offsets(record.arg_offsets.begin(), record.arg_offsets.end());
    unittest_assert(offsets.size() == 3);
    for (size_t offset : record.arg_offsets) {
      unittest_assert(offset < codegen.frame_size());
    }
    unittest_assert(record.code_offset > 0);
  });

  unittest::Test("clone_with_reentry_points").suite(suite).run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder b(&section);
    Block* entry = b.build_block({Type::Ptr});
    Block* then_block = b.build_block({});
    Block* else_block = b.build_block({});
    Block* merge = b.build_block({});

    b.move_to_end(entry);
    Value* state = b.entry_arg(0);
    Value* cond = b.build_load(state, Type::Bool, LoadFlags::None, AliasingGroup(1), 0);
    Value* x = b.build_load(state, Type::Int32, LoadFlags::None, AliasingGroup(2), 4);
    b.build_branch(cond, then_block, else_block);

    b.move_to_end(then_block);
    b.build_store(state, b.build_add(x, b.build_const(Type::Int32, 1)), AliasingGroup(3), 8);
    b.build_jump(merge);

    b.move_to_end(else_block);
    b.build_store(state, b.build_add(x, b.build_const(Type::Int32, 2)), AliasingGroup(3), 8);
    b.build_jump(merge);

    b.move_to_end(merge);
    b.build_exit();

    section.set_ordering(BlockOrdering::Topological);
    section.autoname();
    unittest_assert(!section.verify(std::cerr));

    BindingTimeGroups groups(&section);
    ReentryClosures exits(&section, groups);

    size_t closure_count = 0;
    for (const auto& [inst, closure] : exits) {
      if (!closure.reuse) {
        closure_count++;
      }
    }
    unittest_assert(closure_count >= 1);

    Context cloned_context;
    Allocator cloned_allocator;
    Section cloned(cloned_context, cloned_allocator);
    ReentryClosures cloned_exits = clone_with_reentry_points(&section, exits, &cloned);
    unittest_assert(!cloned.verify(std::cerr));

    size_t reentry_point_count = 0;
    for (Block* block : cloned) {
      for (Inst* inst : *block) {
        if (dynamic_cast<ReentryPointInst*>(inst)) {
          reentry_point_count++;
        }
      }
    }
    unittest_assert(reentry_point_count == closure_count);

    SymbolMap symbols;
    CodeHeap heap;
    X86CodeGen original_codegen(&section, {Reg::phys(12)}, X86CodeGen::Mode::JIT, symbols);
    Fn original_fn = (Fn) original_codegen.deploy(heap);
    X86CodeGen cloned_codegen(&cloned, {Reg::phys(12)}, X86CodeGen::Mode::JIT, symbols);
    Fn cloned_fn = (Fn) cloned_codegen.deploy(heap);

    unittest_assert(cloned_codegen.reentry_points().size() == reentry_point_count);
    for (const X86CodeGen::ReentryPointRecord& record : cloned_codegen.reentry_points()) {
      unittest_assert(record.arg_offsets.size() == record.inst->arg_count());
    }

    for (uint32_t cond_value : {0u, 1u}) {
      alignas(8) uint32_t original_mem[3] = {cond_value, 10, 0};
      alignas(8) uint32_t cloned_mem[3] = {cond_value, 10, 0};
      original_fn((uint8_t*) original_mem);
      cloned_fn((uint8_t*) cloned_mem);
      unittest_assert(original_mem[2] == (cond_value ? 11u : 12u));
      unittest_assert(cloned_mem[2] == original_mem[2]);
    }
  });

  unittest::Test("osr_entry").suite(suite).run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder b(&section);
    Block* entry = b.build_block({Type::Ptr});
    Block* then_block = b.build_block({});
    Block* else_block = b.build_block({});
    Block* merge = b.build_block({});

    b.move_to_end(entry);
    Value* state = b.entry_arg(0);
    Value* cond = b.build_load(state, Type::Bool, LoadFlags::None, AliasingGroup(1), 0);
    Value* x = b.build_load(state, Type::Int32, LoadFlags::None, AliasingGroup(2), 4);
    Value* y = b.build_add(x, b.build_const(Type::Int32, 1000));
    Value* z = b.build_xor(x, b.build_const(Type::Int32, 7));
    BranchInst* guard = b.build_branch(cond, then_block, else_block);

    b.move_to_end(then_block);
    b.build_store(state, b.build_add(y, z), AliasingGroup(3), 8);
    b.build_jump(merge);

    b.move_to_end(else_block);
    b.build_store(state, b.build_sub(y, z), AliasingGroup(3), 8);
    b.build_jump(merge);

    b.move_to_end(merge);
    b.build_exit();

    section.set_ordering(BlockOrdering::Topological);
    section.autoname();
    unittest_assert(!section.verify(std::cerr));

    std::set<Inst*> reentry_points;
    reentry_points.insert(guard);
    ReentryClosures exits(&section, reentry_points);

    Context cloned_context;
    Allocator cloned_allocator;
    Section cloned(cloned_context, cloned_allocator);
    ReentryClosures cloned_exits = clone_with_reentry_points(&section, exits, &cloned);
    unittest_assert(!cloned.verify(std::cerr));

    SymbolMap symbols;
    CodeHeap heap;
    X86CodeGen codegen(&cloned, {Reg::phys(12)}, X86CodeGen::Mode::JIT, symbols);
    const uint8_t* code = (const uint8_t*) codegen.deploy(heap);

    OsrResume resume(&cloned, cloned_exits, codegen, code, symbols);

    uint32_t id = 0;
    const OsrResume::Plan* plan = nullptr;
    for (uint32_t it = 0; it < resume.plans().size(); it++) {
      if (resume.plans()[it].valid) {
        unittest_assert(plan == nullptr);
        id = it;
        plan = &resume.plans()[it];
      }
    }
    unittest_assert(plan != nullptr);
    unittest_assert(!plan->recipe.empty());

    for (uint32_t cond_value : {1u, 0u}) {
      alignas(8) uint32_t mem[3] = {cond_value, 5, 0};
      alignas(8) uint8_t buffer[64] = {};
      std::memcpy(buffer, &id, sizeof(id));
      for (const ReentryClosures::Capture& capture : plan->captures) {
        uint64_t raw;
        if (dynamic_cast<Arg*>(capture.value)) {
          raw = (uint64_t) (uintptr_t) mem;
        } else if (dynmatch(LoadInst, load, capture.value)) {
          raw = load->offset() == 0 ? cond_value : 5;
        } else if (dynamic_cast<AddInst*>(capture.value)) {
          raw = 1005;
        } else if (dynamic_cast<XorInst*>(capture.value)) {
          raw = 5 ^ 7;
        } else {
          unittest_assert(false);
          raw = 0;
        }
        Interpreter::Bits(capture.value->type(), false, raw).store(buffer + capture.offset);
      }
      OsrResume::entry(buffer);
      unittest_assert(mem[2] == (cond_value ? 1005u + 2u : 1005u - 2u));
    }
    unittest_assert(plan->comp != nullptr);
  });

  unittest::Test("osr_narrow_values").suite(suite).run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder b(&section);
    Block* entry = b.build_block({Type::Ptr});
    Block* then_block = b.build_block({});
    Block* else_block = b.build_block({});
    Block* merge = b.build_block({});

    b.move_to_end(entry);
    Value* state = b.entry_arg(0);
    Value* cond = b.build_load(state, Type::Bool, LoadFlags::None, AliasingGroup(1), 0);
    Value* x = b.build_load(state, Type::Int32, LoadFlags::None, AliasingGroup(2), 4);
    Value* flag = b.build_lt_u(x, b.build_const(Type::Int32, 100));
    Value* small = b.build_resize_u(x, Type::Int16);
    Value* frozen = b.build_freeze(b.build_load(state, Type::Bool, LoadFlags::None, AliasingGroup(3), 12));
    BranchInst* guard = b.build_branch(cond, then_block, else_block);

    b.move_to_end(then_block);
    b.build_store(state, b.build_add(b.build_resize_u(small, Type::Int32), b.build_const(Type::Int32, 1)), AliasingGroup(4), 8);
    b.build_store(state, b.build_resize_u(frozen, Type::Int32), AliasingGroup(5), 16);
    b.build_jump(merge);

    b.move_to_end(else_block);
    b.build_store(state, b.build_select(flag, b.build_const(Type::Int32, 7), b.build_const(Type::Int32, 9)), AliasingGroup(4), 8);
    b.build_store(state, b.build_resize_u(frozen, Type::Int32), AliasingGroup(5), 16);
    b.build_jump(merge);

    b.move_to_end(merge);
    b.build_exit();

    section.set_ordering(BlockOrdering::Topological);
    section.autoname();
    unittest_assert(!section.verify(std::cerr));

    std::set<Inst*> reentry_points;
    reentry_points.insert(guard);
    ReentryClosures exits(&section, reentry_points);

    Context cloned_context;
    Allocator cloned_allocator;
    Section cloned(cloned_context, cloned_allocator);
    ReentryClosures cloned_exits = clone_with_reentry_points(&section, exits, &cloned);
    unittest_assert(!cloned.verify(std::cerr));

    SymbolMap symbols;
    CodeHeap heap;
    X86CodeGen codegen(&cloned, {Reg::phys(12)}, X86CodeGen::Mode::JIT, symbols);
    const uint8_t* code = (const uint8_t*) codegen.deploy(heap);

    OsrResume resume(&cloned, cloned_exits, codegen, code, symbols);

    uint32_t id = 0;
    const OsrResume::Plan* plan = nullptr;
    for (uint32_t it = 0; it < resume.plans().size(); it++) {
      if (resume.plans()[it].valid) {
        unittest_assert(plan == nullptr);
        id = it;
        plan = &resume.plans()[it];
      }
    }
    unittest_assert(plan != nullptr);

    for (uint32_t cond_value : {1u, 0u}) {
      alignas(8) uint32_t mem[5] = {cond_value, 5, 0, 0xffffffffu, 0xffffffffu};
      alignas(8) uint8_t buffer[128] = {};
      std::memcpy(buffer, &id, sizeof(id));
      for (const ReentryClosures::Capture& capture : plan->captures) {
        uint64_t raw;
        if (dynamic_cast<Arg*>(capture.value)) {
          raw = (uint64_t) (uintptr_t) mem;
        } else if (dynmatch(LoadInst, load, capture.value)) {
          switch (load->offset()) {
            case 0: raw = cond_value; break;
            case 4: raw = 5; break;
            case 12: raw = 1; break;
            default: unittest_assert(false); raw = 0; break;
          }
        } else if (dynamic_cast<FreezeInst*>(capture.value)) {
          raw = 1;
        } else if (dynamic_cast<LtUInst*>(capture.value)) {
          raw = 1;
        } else if (dynamic_cast<ResizeUInst*>(capture.value)) {
          raw = 5;
        } else {
          unittest_assert(false);
          raw = 0;
        }
        Interpreter::Bits(capture.value->type(), false, raw).store(buffer + capture.offset);
      }
      OsrResume::entry(buffer);
      unittest_assert(mem[2] == (cond_value ? 6u : 7u));
      unittest_assert(mem[4] == 1u);
    }
    unittest_assert(plan->comp != nullptr);
  });

  return suite.finish();
}
