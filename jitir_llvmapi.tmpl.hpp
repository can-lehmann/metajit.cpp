#pragma once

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

#include "llvm/ExecutionEngine/Orc/LLJIT.h"

#include "x86gen.hpp"

namespace metajit {
  class LLVM_API {
  public:
    /* ${llvmapi_defs} */
    llvm::FunctionCallee build_const;
    llvm::FunctionCallee build_const_fast;
    llvm::FunctionCallee build_guard_begin;
    llvm::FunctionCallee build_guard_end;
    llvm::FunctionCallee entry_arg;
    llvm::FunctionCallee is_const_inst;
    llvm::FunctionCallee set_arg;

    LLVM_API(llvm::Module* module) {
      llvm::LLVMContext& context = module->getContext();
      /* ${llvmapi_inits} */

      llvm::FunctionType* build_const_type = llvm::FunctionType::get(
        llvm::PointerType::get(context, 0),
        std::vector<llvm::Type*>({
          llvm::PointerType::get(context, 0),
          llvm::Type::getInt32Ty(context),
          llvm::Type::getInt64Ty(context)
        }),
        false
      );

      build_const = module->getOrInsertFunction("jitir_build_const", build_const_type);
      build_const_fast = module->getOrInsertFunction("jitir_build_const_fast", build_const_type);

      build_guard_begin = module->getOrInsertFunction(
        "jitir_build_guard_begin",
        llvm::FunctionType::get(
          llvm::Type::getInt1Ty(context),
          std::vector<llvm::Type*>({
            llvm::PointerType::get(context, 0),
            llvm::PointerType::get(context, 0)
          }),
          false
        )
      );

      build_guard_end = module->getOrInsertFunction(
        "jitir_build_guard_end",
        llvm::FunctionType::get(
          llvm::Type::getVoidTy(context),
          std::vector<llvm::Type*>({
            llvm::PointerType::get(context, 0)
          }),
          false
        )
      );

      entry_arg = module->getOrInsertFunction(
        "jitir_entry_arg",
        llvm::FunctionType::get(
          llvm::PointerType::get(context, 0),
          std::vector<llvm::Type*>({
            llvm::PointerType::get(context, 0),
            llvm::Type::getInt64Ty(context)
          }),
          false
        )
      );

      is_const_inst = module->getOrInsertFunction(
        "jitir_is_const_inst",
        llvm::FunctionType::get(
          llvm::Type::getInt32Ty(context),
          std::vector<llvm::Type*>({
            llvm::PointerType::get(context, 0)
          }),
          false
        )
      );

      module->getOrInsertFunction(
        "jitir_arg_data",
        llvm::FunctionType::get(
          llvm::PointerType::get(context, 0),
          {llvm::PointerType::get(context, 0), llvm::Type::getInt64Ty(context)},
          false
        )
      );

      set_arg = module->getOrInsertFunction(
        "jitir_set_arg",
        llvm::FunctionType::get(
          llvm::Type::getVoidTy(context),
          std::vector<llvm::Type*>({
            llvm::PointerType::get(context, 0),
            llvm::Type::getInt64Ty(context),
            llvm::PointerType::get(context, 0)
          }),
          false
        )
      );
    }
  };

  extern "C" {
    void* jitir_build_shared_alloca(void* builder_ptr, const void* key, uint64_t size, uint32_t align) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      return builder.build_shared_alloca((const AllocaInst*)key, size, align);
    }

    void* jitir_build_const(void* builder_ptr, uint32_t type, uint64_t value) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      return (void*) builder.build_const((Type) type, value);
    }

    void* jitir_build_const_fast(void* builder_ptr, uint32_t type, uint64_t value) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      return (void*) builder.build_const_fast((Type) type, value);
    }

    bool jitir_build_guard_begin(void* builder_ptr, void* value_ptr) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      Value* value = (Value*)value_ptr;
      return builder.build_guard_begin(value);
    }

    void jitir_build_guard_end(void* builder_ptr) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      builder.build_guard_end();
    }

    void* jitir_entry_arg(void* builder_ptr, uint64_t index) {
      TraceBuilder& builder = *(TraceBuilder*)builder_ptr;
      return (void*) builder.entry_arg(index);
    }

    uint32_t jitir_is_const_inst(void* value_ptr) {
      Value* value = (Value*)value_ptr;
      return value && dynamic_cast<Const*>(value);
    }

    void* jitir_arg_data(void* inst_ptr, uint64_t count) {
      Inst* inst = (Inst*)inst_ptr;
      assert(inst->arg_count() == count + 1);
      return inst->args().data();
    }

    void jitir_set_arg(void* inst_ptr, uint64_t index, void* value_ptr) {
      Inst* inst = (Inst*)inst_ptr;
      Value* value = (Value*)value_ptr;
      inst->set_arg(index, value);
    }
  }

  /* ${build_build_inst} */

  inline std::vector<std::pair<const char*, void*>> api_symbols() {
    std::vector<std::pair<const char*, void*>> symbols;

    #define map_symbol(name) symbols.emplace_back(#name, (void*) &name);

    /* ${map_symbols} */

    map_symbol(jitir_build_const)
    map_symbol(jitir_build_const_fast)
    map_symbol(jitir_build_shared_alloca)
    map_symbol(jitir_build_guard_begin)
    map_symbol(jitir_build_guard_end)
    map_symbol(jitir_entry_arg)
    map_symbol(jitir_is_const_inst)
    map_symbol(jitir_arg_data)
    map_symbol(jitir_set_arg)

    #undef map_symbol

    return symbols;
  }

  inline llvm::Error map_symbols(llvm::orc::LLJIT& jit) {
    llvm::orc::SymbolMap symbol_map;
    for (const auto& [name, address] : api_symbols()) {
      symbol_map.insert({
        jit.mangleAndIntern(name),
        llvm::orc::ExecutorSymbolDef(
          llvm::orc::ExecutorAddr((uint64_t) address),
          llvm::JITSymbolFlags::Callable
        )
      });
    }

    llvm::orc::JITDylib& dylib = jit.getMainJITDylib();
    return dylib.define(llvm::orc::absoluteSymbols(std::move(symbol_map)));
  }

  inline void map_symbols(SymbolMap& symbols) {
    for (const auto& [name, address] : api_symbols()) {
      symbols.add(name, address);
    }
  }
}
