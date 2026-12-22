#pragma once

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

#include <atomic>
#include <cstring>

#include "x86gen.hpp"

#pragma push_macro("throw_error")
#undef throw_error
#ifdef __cpp_exceptions
#define throw_error(Error, message, ...) { \
  std::ostringstream message_stream; \
  message_stream << message; \
  throw Error(message_stream.str(), ##__VA_ARGS__); \
}
#else
#define throw_error(Error, message, ...) { \
  std::cerr << message << std::endl; \
  std::abort(); \
}
#endif

namespace metajit {
  inline ReentryClosures clone_with_reentry_points(Section* section,
                                                   const ReentryClosures& exits,
                                                   Section* cloned) {
    Clone clone(section, cloned);
    ReentryClosures cloned_exits = exits.to_cloned(clone);
    Builder builder(cloned);
    for (Block* block : *cloned) {
      for (Inst* inst : *block) {
        if (cloned_exits.has(inst)) {
          ReentryClosures::Closure& closure = cloned_exits.at(inst);
          if (closure.reuse) {
            continue;
          }
          builder.move_before(block, inst);
          ReentryPointInst* reentry_point = builder.build_reentry_point(closure.live.size(), closure.id);
          for (size_t it = 0; it < closure.live.size(); it++) {
            reentry_point->set_arg(it, closure.live[it]);
          }
        }
      }
    }
    cloned->autoname();
    return cloned_exits;
  }

  using OsrReentryFn = void(* [[clang::preserve_none]])(uint8_t*);

  struct OsrTransfer {
    const uint8_t* target = nullptr;
    const uint8_t* comp = nullptr;
    uint64_t frame_size = 0;
  };

  [[gnu::naked]] [[clang::preserve_none]] inline void osr_enter(uint8_t* buffer, uint8_t* transfer) {
    asm volatile(
      "movq 0(%%r13), %%rax\n"
      "movq 8(%%r13), %%rdx\n"
      "movq 16(%%r13), %%rcx\n"
      "movq %%r12, %%r13\n"
      "subq %%rcx, %%rsp\n"
      "pushq %%rax\n"
      "leaq 8(%%rsp), %%r12\n"
      "callq *%%rdx\n"
      "popq %%rax\n"
      "jmpq *%%rax\n"
      ::: "memory"
    );
  }

  class OsrResume {
  public:
    struct Plan {
      bool valid = false;
      size_t code_offset = 0;
      std::vector<ReentryClosures::Capture> captures;
      std::vector<NamedValue*> live;
      std::vector<size_t> slots;
      std::vector<Inst*> recomputed;
      const uint8_t* comp = nullptr;
    };
  private:
    const uint8_t* _code = nullptr;
    size_t _frame_size = 0;
    Section* _section = nullptr;
    SymbolMap _symbols;
    std::vector<Plan> _plans;
    CodeHeap _heap;
    OsrTransfer _transfer;
    std::atomic<uint64_t> _resumes{0};
    std::atomic<uint64_t> _compiles{0};

    OsrReentryFn _entry = nullptr;

    static void collect(NamedValue* value,
                        const std::unordered_set<NamedValue*>& captured,
                        std::unordered_set<NamedValue*>& visited,
                        std::vector<Inst*>& recomputed) {
      if (captured.find(value) != captured.end()) {
        return;
      }
      if (!visited.insert(value).second) {
        return;
      }
      Inst* inst = dynamic_cast<Inst*>(value);
      if (!inst) {
        throw_error(std::runtime_error, "osr resume value is neither captured nor recomputable");
      }
      for (Value* arg : inst->args()) {
        if (arg->is_named()) {
          collect((NamedValue*) arg, captured, visited, recomputed);
        }
      }
      recomputed.push_back(inst);
    }

    const uint8_t* compile(Plan& plan) {
      _compiles.fetch_add(1, std::memory_order_relaxed);
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      builder.move_to_end(builder.build_block({Type::Ptr, Type::Ptr}));
      Value* frame = builder.entry_arg(0);
      Value* buffer = builder.entry_arg(1);
      NameMap<Value*> values(_section);
      BlockMap<Block*> blocks(_section);
      for (const ReentryClosures::Capture& capture : plan.captures) {
        values[capture.value] = builder.build_load(
          buffer,
          capture.value->type(),
          LoadFlags::None,
          AliasingGroup(0),
          capture.offset
        );
      }
      for (Inst* inst : plan.recomputed) {
        values[inst] = Clone::clone(inst, builder, blocks, values);
      }
      for (size_t it = 0; it < plan.live.size(); it++) {
        Value* value = values.at(plan.live[it]);
        if (value->type() == Type::Ptr) {
          value = builder.build_bit_cast(value, Type::Int64);
        } else if (is_int_or_bool(value->type())) {
          if (value->type() != Type::Int64) {
            value = builder.build_resize_u(value, Type::Int64);
          }
        } else if (type_size(value->type()) != 8) {
          builder.build_store(frame, builder.build_const(Type::Int64, 0), AliasingGroup(0), plan.slots[it]);
        }
        builder.build_store(frame, value, AliasingGroup(0), plan.slots[it]);
      }
      builder.build_exit();
      section.set_ordering(BlockOrdering::Topological);
      X86CodeGen codegen(&section, {Reg::phys(12), Reg::phys(13)}, X86CodeGen::Mode::JIT, _symbols);
      return (const uint8_t*) codegen.deploy(_heap);
    }

    void prepare(Plan& plan) {
      _resumes.fetch_add(1, std::memory_order_relaxed);
      if (plan.comp == nullptr) {
        plan.comp = compile(plan);
      }
      _transfer.target = _code + plan.code_offset;
      _transfer.comp = plan.comp;
      _transfer.frame_size = _frame_size;
    }

    [[clang::preserve_none]] static void resume(uint8_t* buffer, uint8_t* data) {
      OsrResume* self = (OsrResume*) data;
      uint32_t id;
      std::memcpy(&id, buffer, sizeof(id));
      if (id >= self->_plans.size() || !self->_plans[id].valid) {
        std::cerr << "no osr plan for reentry closure " << id << std::endl;
        std::abort();
      }
      self->prepare(self->_plans[id]);
      [[clang::musttail]] return osr_enter(buffer, (uint8_t*) &self->_transfer);
    }

    OsrReentryFn compile_entry() {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      builder.move_to_end(builder.build_block({Type::Ptr}));
      builder.build_call(
        builder.build_const(Type::Ptr, (uint64_t) (uintptr_t) &resume),
        Type::Void,
        {builder.entry_arg(0), builder.build_const(Type::Ptr, (uint64_t) (uintptr_t) this)},
        CallConv::PreserveNone,
        CallFlags::MustTail
      );
      builder.build_exit();
      section.set_ordering(BlockOrdering::Topological);
      X86CodeGen codegen(&section, {Reg::phys(12)});
      return (OsrReentryFn) codegen.deploy(_heap);
    }
  public:
    OsrResume(Section* osr_section,
              ReentryClosures& closures,
              const X86CodeGen& codegen,
              const uint8_t* code,
              const SymbolMap& symbols):
        _code(code),
        _frame_size(codegen.frame_size()),
        _section(osr_section),
        _symbols(symbols) {
      std::unordered_map<uint32_t, const X86CodeGen::ReentryPointRecord*> records;
      for (const X86CodeGen::ReentryPointRecord& record : codegen.reentry_points()) {
        records[record.inst->id()] = &record;
      }
      for (auto& [inst, closure] : closures) {
        if (closure.reuse) {
          continue;
        }
        const X86CodeGen::ReentryPointRecord* record = records.at(closure.id);
        if (_plans.size() <= closure.id) {
          _plans.resize(closure.id + 1);
        }
        Plan& plan = _plans[closure.id];
        plan.code_offset = record->code_offset;
        plan.captures = closure.captures;
        plan.live = closure.live;
        plan.slots = record->arg_offsets;
        assert(plan.slots.size() == plan.live.size());
        for (size_t it = 0; it < plan.live.size(); it++) {
          assert(record->inst->arg(it) == plan.live[it]);
        }
        std::unordered_set<NamedValue*> captured;
        std::unordered_set<NamedValue*> visited;
        for (const ReentryClosures::Capture& capture : plan.captures) {
          captured.insert(capture.value);
        }
        for (NamedValue* value : plan.live) {
          collect(value, captured, visited, plan.recomputed);
        }
        plan.valid = true;
      }
      _entry = compile_entry();
    }

    const std::vector<Plan>& plans() const { return _plans; }

    void write_stats(std::ostream& out) const {
      out << "OSR resumes " << _resumes.load()
          << " compiled prologues " << _compiles.load() << std::endl;
    }

    OsrReentryFn entry() const { return _entry; }
  };
}

#pragma pop_macro("throw_error")
