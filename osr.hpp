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

namespace metajit {
  inline ReentryClosures clone_with_savepoints(Section* section,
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
          SavepointInst* savepoint = builder.build_savepoint(closure.live.size(), closure.id);
          for (size_t it = 0; it < closure.live.size(); it++) {
            savepoint->set_arg(it, closure.live[it]);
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
    const uint8_t* image = nullptr;
    uint64_t frame_size = 0;
  };

  [[gnu::naked]] [[clang::preserve_none]] inline void osr_enter(uint8_t* transfer) {
    asm volatile(
      "movq 8(%%r12), %%rsi\n"
      "movq 16(%%r12), %%rcx\n"
      "movq 0(%%r12), %%rax\n"
      "subq %%rcx, %%rsp\n"
      "movq %%rsp, %%rdi\n"
      "rep movsb\n"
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
      std::vector<Inst*> recipe;
    };
  private:
    const uint8_t* _code = nullptr;
    size_t _frame_size = 0;
    std::vector<Plan> _plans;
    Interpreter _interp;
    std::vector<uint8_t> _image;
    OsrTransfer _transfer;
    OsrReentryFn _fallback = nullptr;
    std::atomic<uint64_t> _resumes{0}, _fallbacks{0};

    inline static OsrResume* _instance = nullptr;

    static void collect(NamedValue* value,
                        const std::unordered_set<NamedValue*>& captured,
                        std::unordered_set<NamedValue*>& visited,
                        std::vector<Inst*>& recipe) {
      if (captured.find(value) != captured.end()) {
        return;
      }
      if (!visited.insert(value).second) {
        return;
      }
      Inst* inst = dynamic_cast<Inst*>(value);
      if (!inst) {
        throw std::runtime_error("osr resume value is neither captured nor recomputable");
      }
      for (Value* arg : inst->args()) {
        if (arg->is_named()) {
          collect((NamedValue*) arg, captured, visited, recipe);
        }
      }
      recipe.push_back(inst);
    }

    void prepare(uint8_t* buffer, Plan& plan) {
      _resumes.fetch_add(1, std::memory_order_relaxed);
      for (const ReentryClosures::Capture& capture : plan.captures) {
        _interp.set(capture.value, Interpreter::Bits::load(buffer + capture.offset, capture.value->type()));
      }
      for (Inst* inst : plan.recipe) {
        _interp.execute(inst);
      }
      for (size_t it = 0; it < plan.live.size(); it++) {
        Interpreter::Bits bits = _interp.get(plan.live[it]);
        uint64_t raw = bits.is_poison ? 0 : bits.value;
        std::memcpy(_image.data() + plan.slots[it], &raw, sizeof(raw));
      }
      _transfer.target = _code + plan.code_offset;
      _transfer.image = _image.data();
      _transfer.frame_size = _frame_size;
    }
  public:
    OsrResume(Section* osr_section,
              ReentryClosures& closures,
              const X86CodeGen& codegen,
              const uint8_t* code):
        _code(code),
        _frame_size(codegen.frame_size()),
        _interp(osr_section, {Interpreter::Bits::constant(Type::Ptr, 0)}) {
      _image.resize(_frame_size + sizeof(uint64_t));
      std::unordered_map<uint32_t, const X86CodeGen::SavepointRecord*> records;
      for (const X86CodeGen::SavepointRecord& record : codegen.savepoints()) {
        records[record.inst->id()] = &record;
      }
      for (auto& [inst, closure] : closures) {
        if (closure.reuse) {
          continue;
        }
        const X86CodeGen::SavepointRecord* record = records.at(closure.id);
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
          collect(value, captured, visited, plan.recipe);
        }
        plan.valid = true;
      }
      _instance = this;
    }

    void set_fallback(OsrReentryFn fallback) {
      _fallback = fallback;
    }

    const std::vector<Plan>& plans() const { return _plans; }

    void write_stats(std::ostream& out) const {
      out << "OSR resumes " << _resumes.load() << " fallbacks " << _fallbacks.load() << std::endl;
    }

    [[clang::preserve_none]] static void entry(uint8_t* buffer) {
      OsrResume* self = _instance;
      uint32_t id;
      std::memcpy(&id, buffer, sizeof(id));
      if (id >= self->_plans.size() || !self->_plans[id].valid) {
        self->_fallbacks.fetch_add(1, std::memory_order_relaxed);
        [[clang::musttail]] return self->_fallback(buffer);
      }
      self->prepare(buffer, self->_plans[id]);
      [[clang::musttail]] return osr_enter((uint8_t*) &self->_transfer);
    }
  };
}
