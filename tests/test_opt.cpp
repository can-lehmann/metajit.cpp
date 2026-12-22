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

#include "diff.hpp"

#include "../../unittest.cpp/unittest.hpp"

using namespace metajit;
using namespace metajit::test;

void test_saturating_use_counts() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* entry = builder.build_block({Type::Int32, Type::Int32, Type::Ptr});
  Block* next = builder.build_block({Type::Int32});
  builder.move_to_end(entry);
  Inst* shared = builder.build_add(entry->arg(0), entry->arg(0));
  Inst* unused = builder.build_sub(entry->arg(0), entry->arg(1));
  builder.build_or(unused, shared);
  builder.build_jump(next, {shared});
  builder.move_to_end(next);
  Inst* result = builder.build_xor(shared, next->arg(0));
  StoreInst* store = builder.build_store(entry->arg(2), result, 0, 0);
  CommentInst* comment = builder.build_comment("retained");
  MetadataInst* marker = builder.build_metadata(1, MetadataKind::LifetimeEnd);
  marker->set_arg(0, entry->arg(2));
  Inst* exit = builder.build_exit();
  section.autoname();

  SaturatingUseCounts counts(&section);
  unittest_assert(counts.at(entry->arg(0)) == 2);
  unittest_assert(counts.at(entry->arg(1)) == 0);
  unittest_assert(counts.at(shared) == 2);
  unittest_assert(counts.at(unused) == 0);
  unittest_assert(counts.is_dead(unused));
  unittest_assert(!counts.is_dead(shared));
  unittest_assert(counts.at(store) == 0 && !counts.is_dead(store));
  unittest_assert(counts.at(comment) == 0 && !counts.is_dead(comment));
  unittest_assert(!counts.is_dead(marker));
  unittest_assert(counts.at(entry->arg(2)) == 2);
  unittest_assert(counts.at(exit) == 0 && !counts.is_dead(exit));
  counts.invalidate(unused);
  unittest_assert(!counts.is_dead(unused));
  unittest_assert(counts.at(next->arg(0)) == 1);
  counts.remove_use(shared);
  unittest_assert(counts.at(shared) == 1);
  counts.remove_use(shared);
  unittest_assert(counts.at(shared) == 0);
  counts.add_use(shared);
  unittest_assert(counts.at(shared) == 1);
  counts.invalidate(shared);
  counts.remove_use(shared);
  counts.add_use(shared);
  unittest_assert(counts.at(shared) == SaturatingUseCounts::unknown);

  Value* constant = builder.build_const(Type::Int32, 7);
  counts.add_use(constant);
  counts.remove_use(constant);
  counts.invalidate(constant);
  unittest_assert(counts.at(constant) == SaturatingUseCounts::unknown);

  builder.set_next_name();
  builder.move_before(next, next->terminator());
  Inst* fresh = builder.build_add(shared, constant);
  counts.add_use(fresh);
  counts.remove_use(fresh);
  counts.invalidate(fresh);
  unittest_assert(counts.at(fresh) == SaturatingUseCounts::unknown);
  unittest_assert(!counts.is_dead(fresh));
  section.autoname();
  SaturatingUseCounts recomputed(&section);
  unittest_assert(recomputed.at(shared) == 2);
  unittest_assert(recomputed.at(fresh) == 0);
}

void test_saturating_use_counts_saturation() {
  for (size_t uses : {size_t(254), size_t(255), size_t(256)}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Int32, Type::Ptr});
    builder.move_to_end(block);
    Value* value = block->arg(0);
    Value* constant = builder.build_const(Type::Int32, 7);
    for (size_t index = 0; index < uses; index++) {
      builder.build_store(block->arg(1), builder.build_add(value, constant), 0, 0);
    }
    builder.build_exit();
    section.autoname();
    SaturatingUseCounts counts(&section);
    unittest_assert(counts.at(value) == std::min(uses, size_t(255)));
    counts.remove_use(value);
    unittest_assert(counts.at(value) == (uses == 254 ? 253 : 255));
    counts.add_use(value);
    counts.add_use(value);
    counts.remove_use(value);
    unittest_assert(counts.at(value) == SaturatingUseCounts::unknown);
  }
}

void test_saturating_use_counts_loop() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* entry = builder.build_block({Type::Int32, Type::Bool, Type::Ptr});
  Block* loop = builder.build_block({Type::Int32});
  Block* backedge = builder.build_block();
  Block* exit = builder.build_block();
  builder.move_to_end(entry);
  Inst* shared = builder.build_add(entry->arg(0), entry->arg(0));
  builder.build_jump(loop, {shared});
  builder.move_to_end(loop);
  Inst* dead = builder.build_sub(shared, loop->arg(0));
  builder.build_xor(dead, shared);
  builder.build_branch(entry->arg(1), backedge, exit);
  builder.move_to_end(backedge);
  Inst* carried = builder.build_add(loop->arg(0), shared);
  builder.build_jump(loop, {carried});
  builder.move_to_end(exit);
  builder.build_store(entry->arg(2), loop->arg(0), 0, 0);
  builder.build_exit();
  section.order_blocks(BlockOrdering::Dominator);
  section.autoname();
  unittest_assert(!section.verify(std::cout));

  SaturatingUseCounts counts(&section);
  unittest_assert(counts.at(entry->arg(0)) == 2);
  unittest_assert(counts.at(entry->arg(1)) == 1);
  unittest_assert(counts.at(shared) == 2);
  unittest_assert(counts.at(loop->arg(0)) == 2);
  unittest_assert(counts.at(carried) == 1);
  unittest_assert(counts.at(dead) == 0);

  DeadCodeElim::run(&section);
  SaturatingUseCounts recomputed(&section);
  Uses uses(&section);
  for (Block* block : section) {
    for (Arg* arg : block->args()) {
      unittest_assert(recomputed.at(arg) == uses.at(arg).size());
    }
    for (Inst* inst : *block) {
      unittest_assert(recomputed.at(inst) == uses.at(inst).size());
    }
  }
}

void test_simplify_skip_dead() {
  for (bool trace : {false, true}) {
    for (size_t uses : {size_t(1), size_t(255)}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* entry = builder.build_block({Type::Ptr, Type::Int32});
      Block* next = builder.build_block();
      builder.move_to_end(entry);
      Value* x = entry->arg(1);
      Value* zero = builder.build_const(Type::Int32, 0);
      Inst* dead = builder.build_add(x, zero);
      Inst* dead_chain = builder.build_or(dead, zero);
      Inst* dead_constant = builder.build_add(builder.build_const(Type::Int32, 1),
                                              builder.build_const(Type::Int32, 2));
      Inst* dead_constant_user = builder.build_add(dead_constant, x);
      Inst* live = builder.build_add(x, zero);
      std::vector<StoreInst*> stores;
      for (size_t index = 0; index < uses; index++) {
        stores.push_back(builder.build_store(entry->arg(0), live, 0, 0));
      }
      Inst* dead_live_user = builder.build_add(live, zero);
      Inst* outside = builder.build_add(x, zero);
      Inst* dead_outside_user = builder.build_add(outside, zero);
      builder.build_jump(next);
      builder.move_to_end(next);
      StoreInst* outside_store = builder.build_store(entry->arg(0), outside, 0, 8);
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      if (trace) {
        Chain chain;
        chain.add(entry);
        SimplifyTrace::run(&section, &chain);
      } else {
        Simplify::run(&section, 2);
        unittest_assert(outside_store->value() == x);
      }
      bool found_dead = false;
      bool found_chain = false;
      for (Inst* inst : *entry) {
        found_dead |= inst == dead;
        found_chain |= inst == dead_chain;
      }
      unittest_assert(found_dead && found_chain);
      unittest_assert(dead_chain->arg(0) == dead);
      unittest_assert(dead_constant_user->arg(0) == dead_constant);
      unittest_assert(dead_live_user->arg(0) == x);
      unittest_assert(dead_outside_user->arg(0) == x);
      for (StoreInst* store : stores) {
        unittest_assert(store->value() == x);
      }
      unittest_assert(!section.verify(std::cout));
      DeadCodeElim::run(&section);
      unittest_assert(!section.verify(std::cout));
      for (uint64_t input : {uint64_t(0), uint64_t(42), uint64_t(0xffffffff)}) {
        uint64_t values[2] = {};
        Interpreter interpreter(&section, {Interpreter::Bits::constant(values),
                                 Interpreter::Bits::constant(Type::Int32, input)});
        unittest_assert(interpreter.run() == Interpreter::Event::Exit);
        unittest_assert(values[0] == input && values[1] == input);
      }
    }
  }
}

void check_simplify(const std::string& expected, Section* section) {
  metajit::Simplify::run(section, 1);
  std::stringstream ss;
  section->write(ss);
  if (ss.str() != expected) {
    std::cerr << "Expected:\n" << expected << "\n\nGot:\n" << ss.str() << std::endl;
  }
  unittest_assert(ss.str() == expected);
}

void check_simplify_text(const std::string& input, const std::string& expected) {
  Context context;
  Allocator allocator;
  std::istringstream input_stream(input);
  Section* section = SectionReader<Builder>::read_section(context, allocator, input_stream);
  section->order_blocks(BlockOrdering::Dominator);
  unittest_assert(!section->verify(std::cout));
  std::istringstream expected_stream(expected);
  Section* expected_section = SectionReader<Builder>::read_section(context, allocator, expected_stream);
  std::ostringstream normalized;
  expected_section->write(normalized);
  check_simplify(normalized.str(), section);
  unittest_assert(!section->verify(std::cout));
  delete expected_section;
  delete section;
}

void test_simplify_overwritten_bytes() {
  check_simplify_text(R"(section {
b0(%0: Ptr, %1: Int16, %2: Int16, %3: Int16, %4: Int16):
  %5 = Or %1, %2
  %6 = And %5, 65280:Int16
  %7 = Or %6, %3
  %8 = And %7, 255:Int16
  %9 = Or %8, %4
  Store %0, %9, flags={}, aliasing=0, offset=0
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int16, %2: Int16, %3: Int16, %4: Int16):
  %5 = Or %1, %2
  %6 = And %5, 65280:Int16
  %7 = Or %6, %3
  %8 = And %3, 255:Int16
  %9 = Or %8, %4
  Store %0, %9, flags={}, aliasing=0, offset=0
  Exit
}
)");
}

void test_used_bits_missing_values() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Ptr, Type::Int32});
  builder.move_to_end(block);
  Value* x = block->arg(1);
  Inst* masked = builder.build_and(x, builder.build_const(Type::Int32, 255));
  Value* narrowed = builder.build_resize_u(masked, Type::Int8);
  builder.build_store(block->arg(0), narrowed, 0, 0);
  builder.build_exit();
  section.order_blocks(BlockOrdering::Dominator);
  section.autoname();
  UsedBits used(&section);
  unittest_assert(used.at(masked).used == 255);
  unittest_assert(used.at(x).used == type_mask(Type::Int32));
  unittest_assert(used.at(builder.build_const(Type::Int8, 0)).used == 255);
  builder.set_next_name();
  builder.move_before(block, block->terminator());
  Inst* fresh = builder.build_and(x, builder.build_const(Type::Int32, 1));
  unittest_assert(used.at(fresh).type == Type::Int32);
  unittest_assert(used.at(fresh).used == type_mask(Type::Int32));
  section.autoname();
  UsedBits recomputed(&section);
  unittest_assert(recomputed.at(fresh).used == 0);
}

void test_simplify_used_bits_recompute() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Ptr, Type::Int16});
  builder.move_to_end(block);
  Value* x = block->arg(1);
  Inst* masked = builder.build_and(x, builder.build_const(Type::Int16, 255));
  Value* resized = builder.build_resize_s(masked, Type::Int32);
  Value* shifted = builder.build_shl(resized, builder.build_const(Type::Int32, 24));
  StoreInst* output = builder.build_store(block->arg(0), shifted, 0, 0);
  builder.build_exit();
  section.order_blocks(BlockOrdering::Dominator);
  Simplify::run(&section, 1);
  ShlInst* result = dynamic_cast<ShlInst*>(output->value());
  unittest_assert(result);
  ResizeXInst* first = dynamic_cast<ResizeXInst*>(result->arg(0));
  unittest_assert(first && first->arg(0) == masked);
  Simplify::run(&section, 1);
  result = dynamic_cast<ShlInst*>(output->value());
  unittest_assert(result);
  ResizeXInst* second = dynamic_cast<ResizeXInst*>(result->arg(0));
  unittest_assert(second && second->arg(0) == x);
  unittest_assert(!section.verify(std::cout));
  for (uint64_t input : {uint64_t(0), uint64_t(1), uint64_t(0x1234), uint64_t(0xffff)}) {
    uint64_t value = 0;
    Interpreter interpreter(&section, {Interpreter::Bits::constant(&value),
                             Interpreter::Bits::constant(Type::Int16, input)});
    unittest_assert(interpreter.run() == Interpreter::Event::Exit);
    unittest_assert(value == ((input & 255) << 24));
  }
}

void test_simplify_used_bits_xor_or_constants() {
  for (Type type : {Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Ptr, type});
    builder.move_to_end(block);
    Value* x = block->arg(1);
    uint64_t high = type_mask(type) & ~uint64_t(255);
    Value* inverted = builder.build_xor(x, builder.build_const(type, high));
    Value* set = builder.build_or(x, builder.build_const(type, high | 3));
    Value* flipped = builder.build_xor(x, builder.build_const(type, high | 3));
    StoreInst* xor_output = builder.build_store(block->arg(0), builder.build_resize_u(inverted, Type::Int8), 0, 0);
    StoreInst* or_output = builder.build_store(block->arg(0), builder.build_resize_u(set, Type::Int8), 0, 8);
    StoreInst* flipped_output = builder.build_store(block->arg(0), builder.build_resize_u(flipped, Type::Int8), 0, 16);
    builder.build_exit();
    section.order_blocks(BlockOrdering::Dominator);
    Simplify::run(&section, 1);
    ResizeUInst* xor_resize = dynamic_cast<ResizeUInst*>(xor_output->value());
    ResizeUInst* or_resize = dynamic_cast<ResizeUInst*>(or_output->value());
    unittest_assert(xor_resize && xor_resize->arg(0) == x);
    unittest_assert(or_resize);
    OrInst* result = dynamic_cast<OrInst*>(or_resize->arg(0));
    unittest_assert(result && result->arg(0) == x);
    Const* mask = dynamic_cast<Const*>(result->arg(1));
    unittest_assert(mask && mask->value() == 3);
    ResizeUInst* flipped_resize = dynamic_cast<ResizeUInst*>(flipped_output->value());
    unittest_assert(flipped_resize);
    XorInst* flipped_result = dynamic_cast<XorInst*>(flipped_resize->arg(0));
    unittest_assert(flipped_result && flipped_result->arg(0) == x);
    Const* flipped_mask = dynamic_cast<Const*>(flipped_result->arg(1));
    unittest_assert(flipped_mask && flipped_mask->value() == 3);
    unittest_assert(!section.verify(std::cout));
    for (uint64_t input : {uint64_t(0), uint64_t(1), uint64_t(42), type_mask(type)}) {
      uint64_t values[3] = {};
      Interpreter interpreter(&section, {Interpreter::Bits::constant(values),
                               Interpreter::Bits::constant(type, input)});
      unittest_assert(interpreter.run() == Interpreter::Event::Exit);
      unittest_assert(values[0] == (input & 255));
      unittest_assert(values[1] == ((input | 3) & 255));
      unittest_assert(values[2] == ((input ^ 3) & 255));
    }
  }
}

void test_simplify_used_bits_add_constant() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (bool shared : {false, true}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({Type::Ptr, type});
      builder.move_to_end(block);
      Value* x = block->arg(1);
      Inst* sum = builder.build_add(x, builder.build_const(type, 8));
      Value* low_bits = builder.build_and(sum, builder.build_const(type, 7));
      StoreInst* output = builder.build_store(block->arg(0), low_bits, 0, 0);
      if (shared) {
        builder.build_store(block->arg(0), sum, 0, 8);
      }
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      Simplify::run(&section, 1);
      AndInst* masked = dynamic_cast<AndInst*>(output->value());
      unittest_assert(masked && masked->arg(0) == (shared ? (Value*) sum : x));
      unittest_assert(!section.verify(std::cout));
      for (uint64_t input : {uint64_t(0), uint64_t(1), uint64_t(7), type_mask(type)}) {
        uint64_t values[2] = {};
        Interpreter interpreter(&section, {Interpreter::Bits::constant(values),
                                 Interpreter::Bits::constant(type, input)});
        unittest_assert(interpreter.run() == Interpreter::Event::Exit);
        unittest_assert(values[0] == (input & 7));
        if (shared) {
          unittest_assert(values[1] == ((input + 8) & type_mask(type)));
        }
      }
    }
  }
}

void test_simplify_used_bits_other_use() {
  const std::string input = R"(section {
b0(%0: Ptr, %1: Int16, %2: Int16, %3: Int16, %4: Int16):
  %5 = Or %1, %2
  Store %0, %5, flags={}, aliasing=0, offset=2
  %7 = And %5, 65280:Int16
  %8 = Or %7, %3
  %9 = And %8, 255:Int16
  %10 = Or %9, %4
  Store %0, %10, flags={}, aliasing=0, offset=0
  Exit
}
)";
  check_simplify_text(input, R"(section {
b0(%0: Ptr, %1: Int16, %2: Int16, %3: Int16, %4: Int16):
  %5 = Or %1, %2
  Store %0, %5, flags={}, aliasing=0, offset=2
  %7 = And %5, 65280:Int16
  %8 = Or %7, %3
  %9 = And %3, 255:Int16
  %10 = Or %9, %4
  Store %0, %10, flags={}, aliasing=0, offset=0
  Exit
}
)");
}

void test_simplify_used_bits_effects() {
  const std::string input = R"(section {
b0(%0: Ptr, %1: Ptr, %2: Bool, %3: Int32):
  %4 = Load %0, type=Int32, flags={}, aliasing=0, offset=0
  %5 = Call %1, %3, type=Int32, call_conv=Default, flags={}, aliasing=0
  Store %0, %3, flags={}, aliasing=0, offset=4
  Branch %2, true_block=b1, false_block=b2
b1:
  Exit
b2:
  Exit
}
)";
  check_simplify_text(input, input);
}

void test_simplify_used_bits_shl_mask() {
  check_simplify_text(R"(section {
b0(%0: Ptr, %1: Int32):
  %2 = And %1, 255:Int32
  %3 = Shl %2, 24:Int32
  Store %0, %3, flags={}, aliasing=0, offset=0
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32):
  %2 = Shl %1, 24:Int32
  Store %0, %2, flags={}, aliasing=0, offset=0
  Exit
}
)");
}

void test_narrowing_resize_normalization() {
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      if (type_width(target) >= type_width(source)) {
        continue;
      }
      for (bool trace : {false, true}) {
        for (size_t kind = 0; kind < 3; ++kind) {
          Context context;
          Allocator allocator;
          Section section(context, allocator);
          Builder builder(&section);
          Block* block = builder.build_block({Type::Ptr, source});
          builder.move_to_end(block);
          Value* input = block->arg(1);
          for (Value* operand : {input, (Value*) builder.build_poison(source)}) {
            Value* signed_result = builder.fold_resize_s(operand, target);
            Value* unspecified_result = builder.fold_resize_x(operand, target);
            unittest_assert(dynamic_cast<ResizeUInst*>(signed_result));
            unittest_assert(dynamic_cast<ResizeUInst*>(unspecified_result));
            unittest_assert(((Inst*) signed_result)->arg(0) == operand);
            unittest_assert(((Inst*) unspecified_result)->arg(0) == operand);
          }
          Value* resized = kind == 0 ? (Value*) builder.build_resize_u(input, target) :
                           kind == 1 ? (Value*) builder.build_resize_s(input, target) :
                                       builder.build_resize_x(input, target);
          StoreInst* output = builder.build_store(block->arg(0), resized, 0, 0);
          builder.build_exit();
          section.order_blocks(BlockOrdering::Dominator);
          section.autoname();
          if (trace) {
            Chain chain;
            chain.add(block);
            SimplifyTrace::run(&section, &chain);
          } else {
            Simplify::run(&section, 1);
            unittest_assert(dynamic_cast<ResizeUInst*>(output->value()));
            Simplify::run(&section, 4);
          }
          unittest_assert(dynamic_cast<ResizeUInst*>(output->value()));
          unittest_assert(((Inst*) output->value())->arg(0) == input);
          unittest_assert(output->value()->type() == target);
          unittest_assert(!section.verify(std::cout));
        }
      }
    }
  }
}

void test_simplify_widening_resize_used_bits() {
  for (bool signed_ : {false, true}) {
    for (bool high_bits_used : {false, true}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({Type::Ptr, Type::Int8});
      builder.move_to_end(block);
      Value* resized = signed_ ? (Value*) builder.build_resize_s(block->arg(1), Type::Int16) :
                                            builder.build_resize_u(block->arg(1), Type::Int16);
      Value* result = high_bits_used ? resized :
                          builder.build_shl(resized, builder.build_const(Type::Int16, 8));
      StoreInst* output = builder.build_store(block->arg(0), result, 0, 0);
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      Simplify::run(&section, 1);
      if (high_bits_used) {
        unittest_assert(output->value() == resized);
      } else {
        ShlInst* shifted = dynamic_cast<ShlInst*>(output->value());
        unittest_assert(shifted && dynamic_cast<ResizeXInst*>(shifted->arg(0)));
        unittest_assert(((Inst*) shifted->arg(0))->arg(0) == block->arg(1));
      }
      unittest_assert(!section.verify(std::cout));
    }
  }
}

void test_simplify_used_bits_load_address() {
  const std::string input = R"(section {
b0(%0: Ptr, %1: Int64):
  %2 = Add %1, 1:Int64
  %3 = AddPtr %0, %2
  %4 = Load %3, type=Int8, flags={}, aliasing=0, offset=0
  Exit
}
)";
  check_simplify_text(input, input);
}

void test_simplify_overwritten_bytes_differential(Builder& builder, TestData& data) {
  Value* first = data.input(Type::Int16);
  Value* second = data.input(Type::Int16);
  Value* low = data.input(Type::Int16);
  Value* high = data.input(Type::Int16);
  Value* old = builder.build_or(first, second);
  Value* value = builder.build_and(old, builder.build_const(Type::Int16, 0xff00));
  value = builder.build_or(value, low);
  value = builder.build_and(value, builder.build_const(Type::Int16, 0x00ff));
  value = builder.build_or(value, high);
  data.output(value);
  builder.build_exit();
  builder.section()->order_blocks(BlockOrdering::Dominator);
  Section original(builder.section()->context(), builder.section()->allocator());
  Clone::run(builder.section(), &original);
  Simplify::run(builder.section(), 1);
  check_opt_differential(&original, builder.section(), data);
}

void check_simplifycfg(const std::string& expected, Section* section) {
  unittest_assert (!section->verify(std::cout)); // make sure that we start from a valid cfg
  metajit::SimplifyCFG::run(section);
  unittest_assert (!section->verify(std::cout));
  std::stringstream ss;
  section->write(ss);
  if (ss.str() != expected) {
    std::cerr << "Expected:\n" << expected << "\n\nGot:\n" << ss.str() << std::endl;
  }
  unittest_assert(ss.str() == expected);
}

void check_cse(const std::string& expected, Section* section) {
  unittest_assert(!section->verify(std::cout));
  metajit::CommonSubexprElim::run(section);
  unittest_assert(!section->verify(std::cout));
  std::stringstream ss;
  section->write(ss);
  if (ss.str() != expected) {
    std::cerr << "Expected:\n" << expected << "\n\nGot:\n" << ss.str() << std::endl;
  }
  unittest_assert(ss.str() == expected);
}

void check_block_order(const std::string& expected, Section* section, BlockOrdering target_order = BlockOrdering::Natural) {
  section->order_blocks(target_order);
  unittest_assert (!section->verify(std::cout));
  std::stringstream ss;
  section->write(ss);
  if (ss.str() != expected) {
    std::cerr << "Expected:\n" << expected << "\n\nGot:\n" << ss.str() << std::endl;
  }
  unittest_assert(ss.str() == expected);
}

void test_and_or_idempotence_simplify(Builder& builder, TestData& data) {
  Value* input = data.input(Type::Int32);
  Value* value = data.input(Type::Int32);
  Value* other = data.input(Type::Int32);
  Value* masked = builder.fold_and(input, builder.build_const(Type::Int32, 1));
  Value* condition = builder.build_eq(masked, builder.build_const(Type::Int32, 2));
  Value* selected = builder.fold_select(condition, other, value);
  Value* and_result = builder.fold_and(value, selected);
  Value* or_result = builder.fold_or(value, selected);
  unittest_assert(selected != value); // check that folding couldn't do the optimization
  unittest_assert(and_result != value);
  unittest_assert(or_result != value);
  data.output(and_result);
  StoreInst* and_output = dynamic_cast<StoreInst*>(*builder.block()->rbegin());
  unittest_assert(and_output);
  data.output(or_result);
  StoreInst* or_output = dynamic_cast<StoreInst*>(*builder.block()->rbegin());
  unittest_assert(or_output);
  builder.build_exit();

  Simplify::run(builder.section(), 1);

  unittest_assert(and_output->arg(1) == value);
  unittest_assert(or_output->arg(1) == value);
}

void test_natural_order_deep_chain() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  std::vector<Block*> blocks;
  const size_t block_count = 100000;
  blocks.reserve(block_count);
  for (size_t index = 0; index < block_count; index++) {
    blocks.push_back(builder.build_block());
  }
  for (size_t index = 0; index + 1 < block_count; index++) {
    builder.move_to_end(blocks[index]);
    builder.build_jump(blocks[index + 1]);
  }
  builder.move_to_end(blocks.back());
  builder.build_exit();
  for (size_t index = block_count; index-- > 1;) {
    section.remove(blocks[index]);
    section.add(blocks[index]);
  }
  section.set_ordering(BlockOrdering::None);

  section.order_blocks(BlockOrdering::Natural);

  size_t index = 0;
  for (Block* block : section) {
    unittest_assert(index < block_count);
    unittest_assert(block == blocks[index]);
    index++;
  }
  unittest_assert(index == block_count);
  unittest_assert(section.ordering() == BlockOrdering::Topological);
}

void trace_builder_shared_exits() {
  for (int effect = 0; effect < 4; effect++) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    TraceBuilder builder(&section);
    Chain chain;
    builder.set_chain(&chain);
    Block* entry = builder.build_block(std::vector<Type>{Type::Bool, Type::Bool, Type::Ptr});
    builder.move_to_end(entry);
    Value* ptr = entry->arg(2);
    Value* value = builder.build_const(Type::Int32, 42);
    unittest_assert(!builder.build_guard_begin(builder.build_eq(value, value)));
    unittest_assert(builder.block() == entry);
    unittest_assert(!entry->terminator());
    unittest_assert(builder.build_guard_begin(entry->arg(0)));
    Block* failure = builder.block();
    builder.build_store(ptr, value, AliasingGroup(0), 0);
    builder.build_call(builder.build_symbol(Type::Ptr, "reentry"), Type::Void, std::vector<Value*>{ptr});
    builder.build_guard_end();
    if (effect == 1) {
      builder.build_store(ptr, value, AliasingGroup(0), 0);
    } else if (effect == 2) {
      builder.build_call(builder.build_symbol(Type::Ptr, "effect"), Type::Void, std::vector<Value*>{ptr});
    } else if (effect == 3) {
      Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, AliasingGroup(0), 0);
      unittest_assert(!builder.build_store(ptr, loaded, AliasingGroup(0), 0));
    }
    Block* guard_block = builder.block();
    unittest_assert(!builder.build_guard_begin(builder.build_const(Type::Bool, 1)));
    unittest_assert(builder.block() == guard_block);
    unittest_assert(!guard_block->terminator());
    bool needs_closure = builder.build_guard_begin(entry->arg(1));
    unittest_assert(needs_closure == (effect == 1 || effect == 2));
    BranchInst* guard = dynamic_cast<BranchInst*>(guard_block->terminator());
    unittest_assert(guard);
    unittest_assert((guard->false_block() == failure) == !needs_closure);
    if (needs_closure) {
      builder.build_guard_end();
    }
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
    unittest_assert(chain.size() == 3);
  }
}

void trace_builder_failure_store_preserves_forwarding() {
  for (AliasingGroup aliasing : {AliasingGroup(0), AliasingGroup(-1)}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    TraceBuilder builder(&section);
    Block* entry = builder.build_block(std::vector<Type>{Type::Bool, Type::Ptr});
    builder.move_to_end(entry);
    Value* ptr = entry->arg(1);
    Value* value = builder.build_const(Type::Int32, 42);
    builder.build_store(ptr, value, aliasing, 0);
    unittest_assert(builder.build_guard_begin(entry->arg(0)));
    builder.build_store(ptr, builder.build_const(Type::Int32, 7), aliasing, 0);
    builder.build_guard_end();
    unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, aliasing, 0) == value);
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void trace_builder_cond_store_select_forwarding() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool, Type::Int32});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* old_value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);
  builder.build_store(ptr, old_value, -1, 0);
  builder.build_store(ptr, other_value, -2, 8);
  builder.build_cond_store(ptr, entry->arg(2), enable, StoreFlags::None, -1, 0);

  Value* forwarded = builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0);
  dynmatch(SelectInst, select, forwarded);
  unittest_assert(select);
  unittest_assert(select->cond() == enable);
  unittest_assert(select->arg(1) == entry->arg(2));
  unittest_assert(select->arg(2) == old_value);

  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, -2, 8) == other_value);

  unittest_assert(builder.build_cond_store(ptr, forwarded, enable, StoreFlags::None, -1, 0) == nullptr);

  Value* true_enable = builder.build_const(Type::Bool, 1);
  builder.build_cond_store(ptr, other_value, true_enable, StoreFlags::None, -1, 0);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0) == other_value);

  Value* false_enable = builder.build_const(Type::Bool, 0);
  unittest_assert(builder.build_cond_store(ptr, old_value, false_enable, StoreFlags::None, -1, 0) == nullptr);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0) == other_value);

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void check_pass_text(const std::string& input, const std::string& expected, bool dead_store_elim) {
  Context context;
  Allocator allocator;
  std::istringstream stream(input);
  std::unique_ptr<Section> section(SectionReader<>::read_section(context, allocator, stream));
  unittest_assert(!section->verify(std::cout));
  section->order_blocks(BlockOrdering::Dominator);
  if (dead_store_elim) {
    DeadStoreElim::run(section.get());
  } else {
    Simplify::run(section.get(), 2);
  }
  unittest_assert(!section->verify(std::cout));
  std::stringstream actual;
  section->write(actual);
  if (actual.str() != expected) {
    std::cerr << "Expected:\n" << expected << "\nGot:\n" << actual.str();
  }
  unittest_assert(actual.str() == expected);
}

void test_dead_cond_store_elim() {
  check_pass_text(R"(section {
b0(%0: Ptr, %1: Bool, %2: Int32):
  CondStore %0, %2, %1, flags={}, aliasing=-1, offset=0
  Store %0, 42:Int32, flags={}, aliasing=-1, offset=0
  CondStore %0, %2, %1, flags={}, aliasing=-2, offset=0
  %5 = Load %0, type=Int32, flags={}, aliasing=-2, offset=0
  CondStore %0, %2, %1, flags={}, aliasing=-3, offset=0
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Bool, %2: Int32):
  Store %0, 42:Int32, flags={}, aliasing=-1, offset=0
  CondStore %0, %2, %1, flags={}, aliasing=-2, offset=0
  %5 = Load %0, type=Int32, flags={}, aliasing=-2, offset=0
  CondStore %0, %2, %1, flags={}, aliasing=-3, offset=0
  Exit
}
)", true);
}

void trace_builder_cond_store_positive_group_forwarding() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool, Type::Int32});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* old_value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);

  builder.build_store(ptr, old_value, 4, 0);
  builder.build_store(ptr, other_value, 4, 16);
  builder.build_cond_store(ptr, entry->arg(2), enable, StoreFlags::None, 4, 0);

  Value* forwarded = builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 0);
  dynmatch(SelectInst, select, forwarded);
  unittest_assert(select);
  unittest_assert(select->cond() == enable);
  unittest_assert(select->arg(1) == entry->arg(2));
  unittest_assert(select->arg(2) == old_value);

  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 16) == other_value);

  builder.build_cond_store(ptr, entry->arg(2), enable, StoreFlags::None, 4, 32);
  Value* unknown = builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 32);
  unittest_assert(dynamic_cast<LoadInst*>(unknown));

  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 16) == other_value);

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_load_forwarding() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* value = builder.build_const(Type::Int32, 42);

  builder.build_store(ptr, value, -1, 0);
  unittest_assert(builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, -1, 0) == value);

  Value* true_enable = builder.build_const(Type::Bool, 1);
  Value* loaded = builder.build_cond_load(ptr, true_enable, Type::Int32, LoadFlags::None, -3, 0);
  unittest_assert(dynamic_cast<LoadInst*>(loaded));
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, -3, 0) == loaded);

  Value* false_enable = builder.build_const(Type::Bool, 0);
  Value* disabled = builder.build_cond_load(ptr, false_enable, Type::Int32, LoadFlags::None, -4, 0);
  unittest_assert(dynamic_cast<Poison*>(disabled));

  builder.build_store(ptr, value, 5, 16);
  unittest_assert(builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, 5, 16) == value);

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_memory_in_guard() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);

  builder.build_store(ptr, value, -1, 0);

  unittest_assert(builder.build_guard_begin(enable));
  Value* guarded = builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, -1, 0);
  unittest_assert(dynamic_cast<CondLoadInst*>(guarded));
  unittest_assert(builder.build_cond_store(ptr, other_value, enable, StoreFlags::None, -1, 0));
  builder.build_guard_end();

  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0) == value);

  Value* volatile_load = builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::Volatile, -2, 0);
  unittest_assert(dynamic_cast<CondLoadInst*>(volatile_load));

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_memory_add_ptr_folding() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);
  Value* add_ptr = builder.build_add_ptr(ptr, builder.build_const(Type::Int64, 8));

  builder.build_store(ptr, value, 4, 8);
  unittest_assert(builder.build_cond_load(add_ptr, enable, Type::Int32, LoadFlags::None, 4, 0) == value);

  builder.build_cond_store(add_ptr, other_value, enable, StoreFlags::None, 4, 0);
  Value* forwarded = builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 8);
  dynmatch(SelectInst, select, forwarded);
  unittest_assert(select);
  unittest_assert(select->cond() == enable);
  unittest_assert(select->arg(1) == other_value);
  unittest_assert(select->arg(2) == value);

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_load_reuses_exact_load() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);

  Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0);
  unittest_assert(dynamic_cast<LoadInst*>(loaded));
  unittest_assert(builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, -1, 0) == loaded);

  builder.init_store(ptr, builder.build_const(Type::Int64, 3), -1, 0);
  unittest_assert(builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, -1, 0) == loaded);

  Value* unknown = builder.build_cond_load(ptr, enable, Type::Int32, LoadFlags::None, -2, 0);
  unittest_assert(dynamic_cast<CondLoadInst*>(unknown));

  unittest_assert(builder.build_cond_store(ptr, loaded, enable, StoreFlags::None, -3, 0));

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_store_volatile_and_wildcard() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);

  builder.build_store(ptr, value, -1, 0);
  unittest_assert(builder.build_cond_store(ptr, other_value, enable, StoreFlags::Volatile, -2, 8));
  Value* reload = builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0);
  unittest_assert(dynamic_cast<LoadInst*>(reload));

  builder.build_store(ptr, value, -3, 16);
  unittest_assert(builder.build_cond_store(ptr, other_value, enable, StoreFlags::None, 0, 24));
  Value* reload_wildcard = builder.build_load(ptr, Type::Int32, LoadFlags::None, -3, 16);
  unittest_assert(dynamic_cast<LoadInst*>(reload_wildcard));

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_store_exact_old_value_from_load() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* other_value = builder.build_const(Type::Int32, 7);

  Value* loaded = builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0);
  unittest_assert(builder.build_cond_store(ptr, loaded, enable, StoreFlags::None, -1, 0) == nullptr);

  builder.build_cond_store(ptr, other_value, enable, StoreFlags::None, -1, 0);
  Value* forwarded = builder.build_load(ptr, Type::Int32, LoadFlags::None, -1, 0);
  dynmatch(SelectInst, select, forwarded);
  unittest_assert(select);
  unittest_assert(select->cond() == enable);
  unittest_assert(select->arg(1) == other_value);
  unittest_assert(select->arg(2) == loaded);

  Value* wide_value = builder.build_const(Type::Int64, 3);
  builder.build_store(ptr, other_value, -2, 8);
  builder.build_cond_store(ptr, wide_value, enable, StoreFlags::None, -2, 8);
  Value* reload = builder.build_load(ptr, Type::Int64, LoadFlags::None, -2, 8);
  unittest_assert(dynamic_cast<LoadInst*>(reload));

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_store_positive_group_invalidation() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* enable = entry->arg(1);
  Value* value = builder.build_const(Type::Int32, 42);
  Value* other_value = builder.build_const(Type::Int32, 7);

  builder.build_store(ptr, value, 4, 0);
  unittest_assert(builder.build_cond_store(ptr, value, enable, StoreFlags::None, 4, 0) == nullptr);

  Value* near_load = builder.build_load(ptr, Type::Int32, LoadFlags::None, 5, 0);
  Value* far_load = builder.build_load(ptr, Type::Int32, LoadFlags::None, 5, 64);
  builder.build_cond_store(ptr, other_value, enable, StoreFlags::None, 5, 0);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 5, 64) == far_load);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 5, 0) != near_load);

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_cond_store_forgets_overlaps() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* other_ptr = entry->arg(1);
  Value* enable = entry->arg(2);
  Value* value = builder.build_const(Type::Int32, 42);
  Value* wide_value = builder.build_const(Type::Int64, 3);

  builder.build_store(ptr, wide_value, 4, 0);
  builder.build_cond_store(ptr, value, enable, StoreFlags::None, 4, 4);
  unittest_assert(dynamic_cast<LoadInst*>(builder.build_load(ptr, Type::Int64, LoadFlags::None, 4, 0)));

  builder.build_store(ptr, value, 5, 8);
  builder.build_cond_store(ptr, wide_value, enable, StoreFlags::None, 5, 4);
  unittest_assert(dynamic_cast<LoadInst*>(builder.build_load(ptr, Type::Int32, LoadFlags::None, 5, 8)));

  builder.build_store(ptr, value, 6, 0);
  builder.build_cond_store(other_ptr, value, enable, StoreFlags::None, 6, 32);
  unittest_assert(dynamic_cast<LoadInst*>(builder.build_load(ptr, Type::Int32, LoadFlags::None, 6, 0)));

  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_load_reuse() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Ptr, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* other = entry->arg(1);
  Value* byte = builder.build_const(Type::Int8, 7);
  LoadFlags flags = LoadFlags::InBounds;
  Value* first = builder.build_load(ptr, Type::Int32, flags, 4, 32);
  builder.build_store(ptr, byte, 4, 84);
  unittest_assert(builder.build_load(ptr, Type::Int32, flags, 4, 32) == first);
  unittest_assert(builder.build_load(other, Type::Int32, flags, 4, 32) != first);
  unittest_assert(builder.build_load(ptr, Type::Int8, flags, 4, 32) != first);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 32) != first);
  unittest_assert(builder.build_load(ptr, Type::Int32, flags, 4, 36) != first);
  unittest_assert(builder.build_guard_begin(entry->arg(2)));
  builder.build_store(ptr, byte, 0, 32);
  unittest_assert(builder.build_load(ptr, Type::Int32, flags, 4, 32) != first);
  builder.build_guard_end();
  unittest_assert(builder.build_load(ptr, Type::Int32, flags, 4, 32) == first);
  builder.build_store(ptr, byte, 4, 35);
  Value* after_overlap = builder.build_load(ptr, Type::Int32, flags, 4, 32);
  unittest_assert(after_overlap != first);
  builder.build_store(other, byte, 4, 84);
  unittest_assert(builder.build_load(ptr, Type::Int32, flags, 4, 32) != after_overlap);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_load_limit() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* tracked[32];
  for (size_t offset = 0; offset < 32; ++offset) {
    tracked[offset] = builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, offset);
  }
  Value* overflow = builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 32);
  unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 32) != overflow);
  for (size_t offset = 0; offset < 32; ++offset) {
    unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, offset) == tracked[offset]);
  }
  builder.build_store(ptr, builder.build_const(Type::Int8, 0), 4, 0);
  Value* replacement = builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 32);
  unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 32) == replacement);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_store_reuse() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Ptr, Type::Int32, Type::Bool});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* value = entry->arg(2);
  Value* byte = builder.build_const(Type::Int8, 1);
  unittest_assert(builder.build_store(ptr, value, 4, 4));
  unittest_assert(builder.build_store(ptr, byte, 4, 8));
  unittest_assert(!builder.build_store(ptr, value, 4, 4));
  unittest_assert(builder.build_guard_begin(entry->arg(3)));
  unittest_assert(builder.build_store(ptr, byte, 0, 5));
  builder.build_guard_end();
  unittest_assert(!builder.build_store(ptr, value, 4, 4));
  unittest_assert(builder.build_store(ptr, byte, 4, 5));
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 4, 4) != value);
  unittest_assert(builder.build_store(ptr, value, 4, 4));
  unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 5) != byte);
  unittest_assert(!builder.build_store(ptr, byte, 4, 8));
  builder.build_store(entry->arg(1), byte, 4, 4);
  unittest_assert(builder.build_store(ptr, value, 4, 4));
  builder.build_call(builder.build_symbol(Type::Ptr, "callee"), Type::Void, std::vector<Value*>{});
  unittest_assert(builder.build_store(ptr, value, 4, 4));
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_wrapping_store() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* byte = builder.build_const(Type::Int8, 1);
  Value* word = builder.build_const(Type::Int16, 0);
  unittest_assert(builder.build_store(ptr, byte, 4, 0));
  unittest_assert(builder.build_store(ptr, word, StoreFlags::Unaligned, 4, UINT64_MAX));
  unittest_assert(builder.build_store(ptr, byte, 4, 0));
  unittest_assert(builder.build_load(ptr, Type::Int16, LoadFlags::Unaligned, 4, UINT64_MAX) != word);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_wrapping_load() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* byte = builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 0);
  Value* adjacent = builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 1);
  builder.build_store(ptr, builder.build_const(Type::Int16, 0), StoreFlags::Unaligned, 4, UINT64_MAX);
  unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 0) != byte);
  unittest_assert(builder.build_load(ptr, Type::Int8, LoadFlags::None, 4, 1) == adjacent);
  Value* word = builder.build_load(ptr, Type::Int32, LoadFlags::Unaligned, 4, UINT64_MAX - 1);
  builder.build_store(ptr, builder.build_const(Type::Int8, 1), 4, 0);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::Unaligned, 4, UINT64_MAX - 1) != word);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_load_seed() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Ptr});
  builder.move_to_end(entry);
  Value* first = builder.build_load(entry->arg(0), Type::Int32, LoadFlags::None, 3, 8);
  builder.init_store(entry->arg(1), builder.build_const(Type::Int32, 42), 3, 8);
  unittest_assert(builder.build_load(entry->arg(0), Type::Int32, LoadFlags::None, 3, 8) != first);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_positive_load_barriers() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr});
  builder.move_to_end(entry);
  Value* ptr = entry->arg(0);
  Value* callee = builder.build_symbol(Type::Ptr, "callee");
  Value* first = builder.build_load(ptr, Type::Int32, LoadFlags::None, 7, 8);
  builder.build_call(callee, Type::Void, std::vector<Value*>{}, CallConv::Default, CallFlags::None, 9);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 7, 8) == first);
  builder.build_call(callee, Type::Void, std::vector<Value*>{}, CallConv::Default, CallFlags::None, 7);
  Value* after_call = builder.build_load(ptr, Type::Int32, LoadFlags::None, 7, 8);
  unittest_assert(after_call != first);
  builder.build_call(callee, Type::Void, std::vector<Value*>{});
  Value* after_unknown = builder.build_load(ptr, Type::Int32, LoadFlags::None, 7, 8);
  unittest_assert(after_unknown != after_call);
  builder.build_store(ptr, builder.build_const(Type::Int8, 1), 0, 8);
  unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, 7, 8) != after_unknown);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void trace_builder_false_guard() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  TraceBuilder builder(&section);
  builder.move_to_end(builder.build_block(std::vector<Type>{Type::Ptr}));
  Value* ptr = builder.entry_arg(0);
  unittest_assert(builder.build_guard_begin(builder.build_const(Type::Bool, 0)));
  builder.build_store(ptr, builder.build_const(Type::Int8, 42), 0, 0);
  builder.build_guard_end();
  builder.build_store(ptr, builder.build_const(Type::Int8, 7), 0, 0);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
  uint8_t result = 0;
  Interpreter interpreter(&section, {Interpreter::Bits::constant(&result)});
  unittest_assert(interpreter.run() == Interpreter::Event::Exit);
  unittest_assert(result == 42);
}

void trace_builder_failure_load_bypasses_forwarding() {
  for (AliasingGroup aliasing : {AliasingGroup(0), AliasingGroup(-1)}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    TraceBuilder builder(&section);
    Block* entry = builder.build_block(std::vector<Type>{Type::Bool, Type::Ptr});
    builder.move_to_end(entry);
    Value* ptr = entry->arg(1);
    Value* value = builder.build_const(Type::Int32, 42);
    builder.build_store(ptr, value, aliasing, 0);
    unittest_assert(builder.build_guard_begin(entry->arg(0)));
    unittest_assert(dynamic_cast<LoadInst*>(builder.build_load(ptr, Type::Int32, LoadFlags::None, aliasing, 0)));
    unittest_assert(builder.build_store(ptr, value, aliasing, 0));
    AliasingGroup uncached = aliasing < 0 ? AliasingGroup(-2) : AliasingGroup(1);
    Value* failure_load = builder.build_load(ptr, Type::Int32, LoadFlags::None, uncached, 0);
    builder.build_guard_end();
    unittest_assert(builder.build_load(ptr, Type::Int32, LoadFlags::None, aliasing, 0) == value);
    Value* success_load = builder.build_load(ptr, Type::Int32, LoadFlags::None, uncached, 0);
    unittest_assert(dynamic_cast<LoadInst*>(success_load));
    unittest_assert(success_load != failure_load);
    unittest_assert(!builder.build_store(ptr, success_load, uncached, 0));
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void check_fold_text(const std::string& input, const std::string& expected) {
  Context context;
  Allocator allocator;
  std::istringstream input_stream(input);
  Section* section = SectionReader<TraceBuilder>::read_section(context, allocator, input_stream);
  section->order_blocks(BlockOrdering::Dominator);
  unittest_assert(!section->verify(std::cout));
  DeadCodeElim::run(section);
  std::istringstream expected_stream(expected);
  Section* expected_section = SectionReader<Builder>::read_section(context, allocator, expected_stream);
  std::ostringstream actual_text;
  std::ostringstream expected_text;
  section->write(actual_text);
  expected_section->write(expected_text);
  if (actual_text.str() != expected_text.str()) {
    std::cerr << "Expected:\n" << expected_text.str() << "\nGot:\n" << actual_text.str();
  }
  unittest_assert(actual_text.str() == expected_text.str());
  unittest_assert(!section->verify(std::cout));
  delete expected_section;
  delete section;
}

void check_const(Value* value, Type type, uint64_t expected) {
  unittest_assert(dynamic_cast<Const*>(value));
  unittest_assert(value->type() == type);
  unittest_assert(((Const*) value)->value() == expected);
}

void test_fold_add_complement_to_sub() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* a = block->arg(0);
    Value* b = block->arg(1);
    Value* complemented = builder.fold_not(b);
    Const* one = builder.build_const(type, 1);
    for (Value* sum : {builder.fold_add(a, complemented), builder.fold_add(complemented, a)}) {
      for (Value* result : {builder.fold_add(sum, one), builder.fold_add(one, sum)}) {
        unittest_assert(dynamic_cast<SubInst*>(result));
        SubInst* sub = (SubInst*) result;
        unittest_assert(sub->arg(0) == a);
        unittest_assert(sub->arg(1) == b);
        unittest_assert(sub->type() == type);
      }
      Value* different = builder.fold_add(sum, builder.build_const(type, 2));
      unittest_assert(dynamic_cast<AddInst*>(different));
      unittest_assert(((AddInst*) different)->arg(0) == sum);
    }
    Value* sum = builder.fold_add(a, builder.fold_not(a));
    Value* zero = builder.fold_add(sum, one);
    check_const(zero, type, 0);
    Value* different = builder.fold_add(a, builder.fold_xor(b, builder.build_const(type, 2)));
    Value* unchanged = builder.fold_add(different, one);
    unittest_assert(dynamic_cast<AddInst*>(unchanged));
    unittest_assert(((AddInst*) unchanged)->arg(0) == different);
  }
}

void test_fold_sub_eq_zero() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* a = block->arg(0);
    Value* b = block->arg(1);
    Value* difference = builder.build_sub(a, b);
    Const* zero = builder.build_const(type, 0);
    for (Value* result : {builder.fold_eq(difference, zero), builder.fold_eq(zero, difference)}) {
      unittest_assert(dynamic_cast<EqInst*>(result));
      EqInst* eq = (EqInst*) result;
      unittest_assert(eq->arg(0) == a);
      unittest_assert(eq->arg(1) == b);
      unittest_assert(eq->type() == Type::Bool);
    }
    for (Value* result : {builder.fold_ne(difference, zero), builder.fold_ne(zero, difference)}) {
      XorInst* negated = is_not(result);
      unittest_assert(negated);
      unittest_assert(dynamic_cast<EqInst*>(negated->arg(0)));
      EqInst* eq = (EqInst*) negated->arg(0);
      unittest_assert(eq->arg(0) == a);
      unittest_assert(eq->arg(1) == b);
    }
    Value* same = builder.fold_eq(builder.build_sub(a, a), zero);
    check_const(same, Type::Bool, 1);
    Value* different = builder.fold_eq(difference, builder.build_const(type, 1));
    unittest_assert(dynamic_cast<EqInst*>(different));
    unittest_assert(((EqInst*) different)->arg(0) == difference);
  }
}

void test_fold_mul_power_of_two() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    for (size_t shift = 0; shift < type_width(type); shift++) {
      Const* factor = builder.build_const(type, uint64_t(1) << shift);
      for (bool swapped : {false, true}) {
        Value* result = swapped ? builder.fold_mul(factor, input) : builder.fold_mul(input, factor);
        unittest_assert(result->type() == type);
        if (shift == 0) {
          unittest_assert(result == input);
        } else {
          unittest_assert(dynamic_cast<ShlInst*>(result));
          unittest_assert(((ShlInst*) result)->arg(0) == input);
          Value* amount = ((ShlInst*) result)->arg(1);
          check_const(amount, type, shift);
        }
        for (uint64_t value : {uint64_t(0), uint64_t(1), uint64_t(3), type_mask(type)}) {
          Const* constant = builder.build_const(type, value);
          Value* product = swapped ? builder.fold_mul(factor, constant) : builder.fold_mul(constant, factor);
          check_const(product, type, ((constant->value() << shift) & type_mask(type)));
        }
      }
    }
  }
}

void test_fold_mod_u_power_of_two() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    for (size_t bit = 0; bit < type_width(type); bit++) {
      uint64_t divisor = uint64_t(1) << bit;
      Value* constant = builder.build_const(type, divisor);
      Value* result = builder.fold_mod_u(input, constant);
      if (bit == 0) {
        check_const(result, type, 0);
      } else {
        AndInst* mask = dynamic_cast<AndInst*>(result);
        unittest_assert(mask && mask->arg(0) == input);
        check_const(mask->arg(1), type, divisor - 1);
      }
      for (uint64_t value : {uint64_t(0), uint64_t(1), uint64_t(3), type_mask(type)}) {
        Value* folded = builder.fold_mod_u(builder.build_const(type, value), constant);
        check_const(folded, type, value % divisor);
      }
    }
    for (uint64_t divisor : {uint64_t(0), uint64_t(3), uint64_t(5)}) {
      unittest_assert(dynamic_cast<ModUInst*>(builder.fold_mod_u(input, builder.build_const(type, divisor))));
    }
    unittest_assert(dynamic_cast<ModUInst*>(builder.fold_mod_u(input, block->arg(1))));
    TraceBuilder trace(&section);
    trace.move_to_end(block);
    AndInst* traced = dynamic_cast<AndInst*>(trace.build_mod_u(input, builder.build_const(type, 8)));
    unittest_assert(traced && traced->arg(0) == input);
    check_const(traced->arg(1), type, 7);
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_fold_mul_power_of_two_negative() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    for (bool swapped : {false, true}) {
      Const* zero = builder.build_const(type, 0);
      Value* product = swapped ? builder.fold_mul(zero, input) : builder.fold_mul(input, zero);
      check_const(product, type, 0);
      for (uint64_t value : {uint64_t(3), uint64_t(5), type_mask(type)}) {
        Const* factor = builder.build_const(type, value);
        Value* result = swapped ? builder.fold_mul(factor, input) : builder.fold_mul(input, factor);
        unittest_assert(dynamic_cast<MulInst*>(result));
        unittest_assert(((MulInst*) result)->arg(0) == input);
        unittest_assert(((MulInst*) result)->arg(1) == factor);
      }
    }
    unittest_assert(dynamic_cast<MulInst*>(builder.fold_mul(input, block->arg(1))));
  }
}

void test_fold_sub_same_operand() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* result = builder.fold_sub(block->arg(0), block->arg(0));
    check_const(result, type, 0);
  }
}

void test_fold_xor_same_operand() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* result = builder.fold_xor(block->arg(0), block->arg(0));
    check_const(result, type, 0);
  }
}

void test_fold_lt_u_same_operand() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* result = builder.fold_lt_u(block->arg(0), block->arg(0));
    check_const(result, Type::Bool, 0);
  }
}

void test_fold_lt_s_same_operand() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* result = builder.fold_lt_s(block->arg(0), block->arg(0));
    check_const(result, Type::Bool, 0);
  }
}

void test_fold_unmasked_shift_pairs() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int8, %2: Int8, %3: Int8, %4: Int8, %5: Int8, %6: Int8, %7: Int8, %8: Int8, %9: Int8, %10: Int8, %11: Int8, %12: Int8, %13: Int8, %14: Int8, %15: Int8, %16: Int8, %17: Int8, %18: Int8, %19: Int8, %20: Int8, %21: Int8, %22: Int8, %23: Int8, %24: Int8, %25: Int8, %26: Int8):
  %27 = ShrU %1, 1:Int8
  %28 = Shl %27, 1:Int8
  Store %0, %28, flags={}, aliasing=0, offset=0
  %29 = ShrU %2, 1:Int8
  %30 = Shl %29, 1:Int8
  %31 = Or %2, %30
  Store %0, %31, flags={}, aliasing=0, offset=8
  %32 = ShrU %3, 1:Int8
  %33 = Shl %32, 1:Int8
  %34 = Or %33, %3
  Store %0, %34, flags={}, aliasing=0, offset=16
  %35 = Shl %4, 1:Int8
  %36 = Shl %35, 1:Int8
  Store %0, %36, flags={}, aliasing=0, offset=24
  %37 = ShrU %5, 1:Int8
  %38 = Shl %37, 4:Int8
  Store %0, %38, flags={}, aliasing=0, offset=32
  %39 = Shl %6, 1:Int8
  %40 = Shl %39, 4:Int8
  Store %0, %40, flags={}, aliasing=0, offset=40
  %41 = ShrU %7, 1:Int8
  %42 = Shl %41, 7:Int8
  Store %0, %42, flags={}, aliasing=0, offset=48
  %43 = Shl %8, 1:Int8
  %44 = Shl %43, 7:Int8
  Store %0, %44, flags={}, aliasing=0, offset=56
  %45 = ShrU %9, 4:Int8
  %46 = Shl %45, 1:Int8
  Store %0, %46, flags={}, aliasing=0, offset=64
  %47 = Shl %10, 4:Int8
  %48 = Shl %47, 1:Int8
  Store %0, %48, flags={}, aliasing=0, offset=72
  %49 = ShrU %11, 4:Int8
  %50 = Shl %49, 4:Int8
  Store %0, %50, flags={}, aliasing=0, offset=80
  %51 = ShrU %12, 4:Int8
  %52 = Shl %51, 4:Int8
  %53 = Or %12, %52
  Store %0, %53, flags={}, aliasing=0, offset=88
  %54 = ShrU %13, 4:Int8
  %55 = Shl %54, 4:Int8
  %56 = Or %55, %13
  Store %0, %56, flags={}, aliasing=0, offset=96
  %57 = Shl %14, 4:Int8
  %58 = Shl %57, 4:Int8
  Store %0, %58, flags={}, aliasing=0, offset=104
  %59 = ShrU %15, 4:Int8
  %60 = Shl %59, 7:Int8
  Store %0, %60, flags={}, aliasing=0, offset=112
  %61 = Shl %16, 4:Int8
  %62 = Shl %61, 7:Int8
  Store %0, %62, flags={}, aliasing=0, offset=120
  %63 = ShrU %17, 7:Int8
  %64 = Shl %63, 1:Int8
  Store %0, %64, flags={}, aliasing=0, offset=128
  %65 = Shl %18, 7:Int8
  %66 = Shl %65, 1:Int8
  Store %0, %66, flags={}, aliasing=0, offset=136
  %67 = ShrU %19, 7:Int8
  %68 = Shl %67, 4:Int8
  Store %0, %68, flags={}, aliasing=0, offset=144
  %69 = Shl %20, 7:Int8
  %70 = Shl %69, 4:Int8
  Store %0, %70, flags={}, aliasing=0, offset=152
  %71 = ShrU %21, 7:Int8
  %72 = Shl %71, 7:Int8
  Store %0, %72, flags={}, aliasing=0, offset=160
  %73 = ShrU %22, 7:Int8
  %74 = Shl %73, 7:Int8
  %75 = Or %22, %74
  Store %0, %75, flags={}, aliasing=0, offset=168
  %76 = ShrU %23, 7:Int8
  %77 = Shl %76, 7:Int8
  %78 = Or %77, %23
  Store %0, %78, flags={}, aliasing=0, offset=176
  %79 = Shl %24, 7:Int8
  %80 = Shl %79, 7:Int8
  Store %0, %80, flags={}, aliasing=0, offset=184
  %81 = ShrU %25, 1:Int8
  %82 = And %81, %26
  %83 = Shl %82, 1:Int8
  Store %0, %83, flags={}, aliasing=0, offset=192
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int8, %2: Int8, %3: Int8, %4: Int8, %5: Int8, %6: Int8, %7: Int8, %8: Int8, %9: Int8, %10: Int8, %11: Int8, %12: Int8, %13: Int8, %14: Int8, %15: Int8, %16: Int8, %17: Int8, %18: Int8, %19: Int8, %20: Int8, %21: Int8, %22: Int8, %23: Int8, %24: Int8, %25: Int8, %26: Int8):
  %27 = And %1, 254:Int8
  Store %0, %27, flags={}, aliasing=0, offset=0
  Store %0, %2, flags={}, aliasing=0, offset=8
  Store %0, %3, flags={}, aliasing=0, offset=16
  %28 = Shl %4, 2:Int8
  Store %0, %28, flags={}, aliasing=0, offset=24
  %29 = Shl %5, 3:Int8
  %30 = And %29, 240:Int8
  Store %0, %30, flags={}, aliasing=0, offset=32
  %31 = Shl %6, 5:Int8
  Store %0, %31, flags={}, aliasing=0, offset=40
  %32 = Shl %7, 6:Int8
  %33 = And %32, 128:Int8
  Store %0, %33, flags={}, aliasing=0, offset=48
  Store %0, 0:Int8, flags={}, aliasing=0, offset=56
  %34 = ShrU %9, 3:Int8
  %35 = And %34, 254:Int8
  Store %0, %35, flags={}, aliasing=0, offset=64
  %36 = Shl %10, 5:Int8
  Store %0, %36, flags={}, aliasing=0, offset=72
  %37 = And %11, 240:Int8
  Store %0, %37, flags={}, aliasing=0, offset=80
  Store %0, %12, flags={}, aliasing=0, offset=88
  Store %0, %13, flags={}, aliasing=0, offset=96
  Store %0, 0:Int8, flags={}, aliasing=0, offset=104
  %38 = Shl %15, 3:Int8
  %39 = And %38, 128:Int8
  Store %0, %39, flags={}, aliasing=0, offset=112
  Store %0, 0:Int8, flags={}, aliasing=0, offset=120
  %40 = ShrU %17, 6:Int8
  %41 = And %40, 254:Int8
  Store %0, %41, flags={}, aliasing=0, offset=128
  Store %0, 0:Int8, flags={}, aliasing=0, offset=136
  %42 = ShrU %19, 3:Int8
  %43 = And %42, 240:Int8
  Store %0, %43, flags={}, aliasing=0, offset=144
  Store %0, 0:Int8, flags={}, aliasing=0, offset=152
  %44 = And %21, 128:Int8
  Store %0, %44, flags={}, aliasing=0, offset=160
  Store %0, %22, flags={}, aliasing=0, offset=168
  Store %0, %23, flags={}, aliasing=0, offset=176
  Store %0, 0:Int8, flags={}, aliasing=0, offset=184
  %45 = ShrU %25, 1:Int8
  %46 = And %45, %26
  %47 = Shl %46, 1:Int8
  Store %0, %47, flags={}, aliasing=0, offset=192
  Exit
}
)");
}

void test_fold_shift_pairs_int64_boundaries() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int64):
  %2 = ShrU %1, 63:Int64
  %3 = Shl %2, 63:Int64
  Store %0, %3, flags={}, aliasing=0, offset=0
  %4 = ShrU %1, 63:Int64
  %5 = Shl %4, 1:Int64
  Store %0, %5, flags={}, aliasing=0, offset=8
  %6 = ShrU %1, 1:Int64
  %7 = Shl %6, 63:Int64
  Store %0, %7, flags={}, aliasing=0, offset=16
  %8 = Shl %1, 62:Int64
  %9 = Shl %8, 1:Int64
  Store %0, %9, flags={}, aliasing=0, offset=24
  %10 = Shl %1, 1:Int64
  %11 = Shl %10, 63:Int64
  Store %0, %11, flags={}, aliasing=0, offset=32
  %12 = Shl %1, 63:Int64
  %13 = Shl %12, 63:Int64
  Store %0, %13, flags={}, aliasing=0, offset=40
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int64):
  %2 = And %1, 9223372036854775808:Int64
  Store %0, %2, flags={}, aliasing=0, offset=0
  %3 = ShrU %1, 62:Int64
  %4 = And %3, 18446744073709551614:Int64
  Store %0, %4, flags={}, aliasing=0, offset=8
  %5 = Shl %1, 62:Int64
  %6 = And %5, 9223372036854775808:Int64
  Store %0, %6, flags={}, aliasing=0, offset=16
  %7 = Shl %1, 63:Int64
  Store %0, %7, flags={}, aliasing=0, offset=24
  Store %0, 0:Int64, flags={}, aliasing=0, offset=32
  Store %0, 0:Int64, flags={}, aliasing=0, offset=40
  Exit
}
)");
}

void check_resize_or_shl_result(Value* result, Value* input, Type type) {
  ResizeUInst* resize = dynamic_cast<ResizeUInst*>(result);
  unittest_assert(resize && resize->type() == type && resize->arg(0) == input);
}

void test_fold_resize_add_even_bool() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    for (uint64_t constant : {uint64_t(0), uint64_t(2), uint64_t(42), type_mask(type) - 1,
                              uint64_t(1), uint64_t(43), type_mask(type)}) {
      for (bool reversed : {false, true}) {
        Value* c = builder.build_const(type, constant);
        Value* sum = builder.build_add(reversed ? c : x, reversed ? x : c);
        Value* folded = builder.fold_resize_u(sum, Type::Bool);
        ResizeUInst* normalized = dynamic_cast<ResizeUInst*>(builder.fold_resize_x(sum, Type::Bool));
        unittest_assert(normalized);
        Inst* root = builder.build_resize_u(sum, Type::Bool);
        if ((constant & 1) == 0) {
          ResizeUInst* resize = dynamic_cast<ResizeUInst*>(folded);
          unittest_assert(resize && resize->arg(0) == x && resize->type() == Type::Bool);
          unittest_assert(normalized->arg(0) == x);
          ResizeUInst* replacement = dynamic_cast<ResizeUInst*>(builder.try_simplify(root));
          unittest_assert(replacement && replacement->arg(0) == x && replacement->type() == Type::Bool);
        } else {
          ResizeUInst* resize = dynamic_cast<ResizeUInst*>(folded);
          unittest_assert(resize && resize->arg(0) == sum);
          unittest_assert(normalized->arg(0) == sum);
          unittest_assert(builder.try_simplify(root) == nullptr);
        }
      }
    }
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_fold_resize_or_shl() {
  for (Type source : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({source, source, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    for (bool reversed : {false, true}) {
      Value* shifted = builder.build_shl(x, y);
      Value* shared = builder.build_or(reversed ? shifted : x, reversed ? x : shifted);
      check_resize_or_shl_result(builder.fold_resize_u(shared, Type::Bool), x, Type::Bool);
      check_resize_or_shl_result(builder.fold_resize_x(shared, Type::Bool), x, Type::Bool);
      Inst* root = builder.build_resize_u(shared, Type::Bool);
      check_resize_or_shl_result(builder.try_simplify(root), x, Type::Bool);
      Value* unrelated = builder.build_or(x, builder.build_shl(y, x));
      ResizeUInst* retained = dynamic_cast<ResizeUInst*>(builder.fold_resize_u(unrelated, Type::Bool));
      unittest_assert(retained && retained->arg(0) == unrelated);
      for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32}) {
        if (type_width(target) >= type_width(source)) {
          continue;
        }
        for (uint64_t count : {uint64_t(type_width(target) - 1), uint64_t(type_width(target)),
                               uint64_t(type_width(source) - 1), uint64_t(type_width(source))}) {
          Value* shifted_y = builder.build_shl(y, builder.build_const(source, count));
          Value* combined = builder.build_or(reversed ? shifted_y : x, reversed ? x : shifted_y);
          Value* result = builder.fold_resize_u(combined, target);
          if (count >= type_width(target)) {
            check_resize_or_shl_result(result, x, target);
            Inst* truncation = builder.build_resize_u(combined, target);
            check_resize_or_shl_result(builder.try_simplify(truncation), x, target);
          } else {
            ResizeUInst* resize = dynamic_cast<ResizeUInst*>(result);
            unittest_assert(resize && resize->arg(0) == combined);
          }
        }
      }
    }
    Value* extended = builder.build_resize_u(block->arg(2), source);
    Value* original = builder.build_or(extended, builder.build_shl(extended, extended));
    check_resize_or_shl_result(builder.fold_resize_u(original, Type::Bool), extended, Type::Bool);
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_fold_shr_u_shl_equal() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    for (uint64_t shift = 0; shift < type_width(type); shift++) {
      Const* count = builder.build_const(type, shift);
      Value* result = builder.fold_shr_u(builder.fold_shl(x, count), count);
      if (shift == 0) {
        unittest_assert(result == x);
      } else {
        AndInst* masked = dynamic_cast<AndInst*>(result);
        unittest_assert(masked && masked->arg(0) == x);
        check_const(masked->arg(1), type, type_mask(type) >> shift);
      }
    }
    Const* invalid = builder.build_const(type, type_width(type));
    unittest_assert(dynamic_cast<ShrUInst*>(builder.fold_shr_u(builder.build_shl(x, invalid), invalid)));
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_simplify_shr_u_shl_equal() {
  for (bool trace : {false, true}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Ptr, Type::Int8});
    builder.move_to_end(block);
    Value* x = block->arg(1);
    Value* wide = builder.build_resize_x(x, Type::Int32);
    Const* shift = builder.build_const(Type::Int32, 16);
    Value* pair = builder.build_shr_u(builder.build_shl(wide, shift), shift);
    StoreInst* truncated = builder.build_store(block->arg(0), builder.build_resize_x(pair, Type::Int8), 0, 0);
    Value* zero_extended = builder.build_resize_u(x, Type::Int32);
    Value* lossless = builder.build_shr_u(builder.build_shl(zero_extended, shift), shift);
    StoreInst* unchanged = builder.build_store(block->arg(0), lossless, 0, 8);
    builder.build_exit();
    section.order_blocks(BlockOrdering::Dominator);
    section.autoname();
    if (trace) {
      Chain chain;
      chain.add(block);
      SimplifyTrace::run(&section, &chain);
    } else {
      Simplify::run(&section, 3);
    }
    unittest_assert(truncated->value() == x);
    unittest_assert(unchanged->value() == zero_extended);
    unittest_assert(!section.verify(std::cout));
  }
}

void test_simplify_shr_u_shl_known_no_loss_right() {
  for (bool trace : {false, true}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      for (uint64_t left : {uint64_t(1), uint64_t(type_width(type) / 2), uint64_t(type_width(type) - 2)}) {
        Context context;
        Allocator allocator;
        Section section(context, allocator);
        Builder builder(&section);
        Block* block = builder.build_block({Type::Ptr, type});
        builder.move_to_end(block);
        Value* x = builder.build_and(block->arg(1), builder.build_const(type, type_mask(type) >> left));
        Value* shifted = builder.build_shl(x, builder.build_const(type, left));
        StoreInst* shared = builder.build_store(block->arg(0), shifted, 0, 0);
        Value* pair = builder.build_shr_u(shifted, builder.build_const(type, left + 1));
        StoreInst* result = builder.build_store(block->arg(0), pair, 0, 8);
        Inst* losing = builder.build_shr_u(builder.build_shl(block->arg(1), builder.build_const(type, left)),
                                         builder.build_const(type, left + 1));
        Inst* invalid = builder.build_shr_u(shifted, builder.build_const(type, type_width(type)));
        builder.build_exit();
        section.order_blocks(BlockOrdering::Dominator);
        section.autoname();
        KnownBits facts(&section);
        unittest_assert(builder.try_simplify(losing, facts.view()) == nullptr);
        unittest_assert(builder.try_simplify(invalid, facts.view()) == nullptr);
        if (trace) {
          Chain chain;
          chain.add(block);
          SimplifyTrace::run(&section, &chain);
        } else {
          Simplify::run(&section, 2);
        }
        ShrUInst* replacement = dynamic_cast<ShrUInst*>(result->value());
        unittest_assert(replacement && replacement->arg(0) == x);
        check_const(replacement->arg(1), type, 1);
        unittest_assert(shared->value() == shifted);
        unittest_assert(!section.verify(std::cout));
      }
    }
  }
}

void test_builder_is_always_equal() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int8, Type::Int8});
  Const* seven = builder.build_const(Type::Int8, 7);
  unittest_assert(builder.is_always_equal(seven, builder.build_const(Type::Int8, 7)));
  unittest_assert(!builder.is_always_equal(seven, builder.build_const(Type::Int8, 8)));
  unittest_assert(!builder.is_always_equal(seven, builder.build_const(Type::Int16, 7)));
  unittest_assert(builder.is_always_equal(block->arg(0), block->arg(0)));
  unittest_assert(!builder.is_always_equal(block->arg(0), block->arg(1)));
  unittest_assert(!builder.is_always_equal(block->arg(0), seven));
  unittest_assert(builder.is_always_equal(nullptr, nullptr));
  unittest_assert(!builder.is_always_equal(nullptr, seven));
  unittest_assert(!builder.is_always_equal(seven, nullptr));
}

void test_fold_equal_constants_factoring() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    for (bool dual : {false, true}) {
      for (bool swap_left : {false, true}) {
        for (bool swap_right : {false, true}) {
          Value* a = swap_left ? c1 : x;
          Value* b = swap_left ? x : c1;
          Value* c = swap_right ? c2 : y;
          Value* d = swap_right ? y : c2;
          Value* left = dual ? (Value*) builder.build_or(a, b) : builder.build_and(a, b);
          Value* right = dual ? (Value*) builder.build_or(c, d) : builder.build_and(c, d);
          for (bool swap_outer : {false, true}) {
            Value* first = swap_outer ? right : left;
            Value* second = swap_outer ? left : right;
            Value* result = dual ? builder.fold_and(first, second) : builder.fold_or(first, second);
            unittest_assert(dual ? dynamic_cast<OrInst*>(result) != nullptr :
                                   dynamic_cast<AndInst*>(result) != nullptr);
            Inst* outer = (Inst*) result;
            check_const(outer->arg(1), type, 7);
            unittest_assert(dual ? dynamic_cast<AndInst*>(outer->arg(0)) != nullptr :
                                   dynamic_cast<OrInst*>(outer->arg(0)) != nullptr);
            Inst* inner = (Inst*) outer->arg(0);
            unittest_assert((inner->arg(0) == x && inner->arg(1) == y) ||
                            (inner->arg(0) == y && inner->arg(1) == x));
          }
        }
      }
    }
  }
}

void test_fold_equal_constants_absorption() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    for (Value* inner : {builder.build_or(x, c1), builder.build_or(c1, x)}) {
      unittest_assert(builder.is_always_equal(builder.fold_and(inner, c2), c2));
      unittest_assert(builder.is_always_equal(builder.fold_and(c2, inner), c2));
    }
    for (Value* inner : {builder.build_and(x, c1), builder.build_and(c1, x)}) {
      unittest_assert(builder.is_always_equal(builder.fold_or(inner, c2), c2));
      unittest_assert(builder.is_always_equal(builder.fold_or(c2, inner), c2));
    }
  }
}

void test_fold_equal_constants_complement_absorption() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int8});
  builder.move_to_end(block);
  Value* x = block->arg(0);
  Const* c1 = builder.build_const(Type::Int8, 7);
  Const* c2 = builder.build_const(Type::Int8, 7);
  unittest_assert(c1 != c2);
  Value* complement = builder.build_xor(c2, builder.build_const(Type::Int8, 255));
  for (Value* inner : {builder.build_or(x, c1), builder.build_or(c1, x)}) {
    for (Value* result : {builder.fold_and(inner, complement), builder.fold_and(complement, inner)}) {
      unittest_assert(dynamic_cast<AndInst*>(result));
      Inst* inst = (Inst*) result;
      unittest_assert((inst->arg(0) == x && inst->arg(1) == complement) ||
                      (inst->arg(0) == complement && inst->arg(1) == x));
    }
  }
  for (Value* inner : {builder.build_and(x, c1), builder.build_and(c1, x)}) {
    for (Value* result : {builder.fold_or(inner, complement), builder.fold_or(complement, inner)}) {
      unittest_assert(dynamic_cast<OrInst*>(result));
      Inst* inst = (Inst*) result;
      unittest_assert((inst->arg(0) == x && inst->arg(1) == complement) ||
                      (inst->arg(0) == complement && inst->arg(1) == x));
    }
  }
  Value* inner = builder.build_and(c1, x);
  unittest_assert(builder.fold_and(inner, c2) == inner);
  unittest_assert(builder.fold_and(c2, inner) == inner);
}

void test_fold_equal_constants_repeated_or() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    for (Value* inner : {builder.build_or(x, c1), builder.build_or(c1, x)}) {
      unittest_assert(builder.fold_or(inner, c2) == inner);
      unittest_assert(builder.fold_or(c2, inner) == inner);
    }
  }
}

void test_fold_equal_constants_xor_or() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    for (Value* inner : {builder.build_xor(x, c1), builder.build_xor(c1, x)}) {
      for (Value* result : {builder.fold_or(inner, c2), builder.fold_or(c2, inner)}) {
        unittest_assert(dynamic_cast<OrInst*>(result));
        OrInst* outer = (OrInst*) result;
        unittest_assert(outer->arg(0) == x);
        check_const(outer->arg(1), type, 7);
      }
    }
  }
}

void test_fold_equal_constants_negated_or() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    for (Value* inner : {builder.build_or(x, c1), builder.build_or(c1, x)}) {
      Value* negated = builder.fold_not(inner);
      for (Value* result : {builder.fold_or(negated, c2), builder.fold_or(c2, negated)}) {
        unittest_assert(dynamic_cast<OrInst*>(result));
        OrInst* outer = (OrInst*) result;
        check_const(outer->arg(1), type, 7);
        unittest_assert(is_not(outer->arg(0)));
        unittest_assert(is_not(outer->arg(0))->arg(0) == x);
      }
    }
  }
}

void test_fold_equal_constants_select() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, Type::Bool});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    Const* c1 = builder.build_const(type, 7);
    Const* c2 = builder.build_const(type, 7);
    unittest_assert(c1 != c2);
    unittest_assert(builder.fold_select(block->arg(2), c1, c2) == c1);
    Value* different = builder.fold_select(block->arg(2), c1, builder.build_const(type, 8));
    if (type == Type::Bool) {
      unittest_assert(different == block->arg(2));
    } else {
      unittest_assert(dynamic_cast<SelectInst*>(different));
    }
  }
}

void test_fold_or_factoring() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32, %28: Int32, %29: Int32):
  %30 = And %1, %2
  %31 = And %1, %3
  %32 = Or %30, %31
  Store %0, %32, flags={}, aliasing=0, offset=0
  %33 = And %4, %6
  %34 = And %4, %5
  %35 = Or %33, %34
  Store %0, %35, flags={}, aliasing=0, offset=8
  %36 = And %7, %8
  %37 = And %9, %7
  %38 = Or %36, %37
  Store %0, %38, flags={}, aliasing=0, offset=16
  %39 = And %12, %10
  %40 = And %10, %11
  %41 = Or %39, %40
  Store %0, %41, flags={}, aliasing=0, offset=24
  %42 = And %14, %13
  %43 = And %13, %15
  %44 = Or %42, %43
  Store %0, %44, flags={}, aliasing=0, offset=32
  %45 = And %16, %18
  %46 = And %17, %16
  %47 = Or %45, %46
  Store %0, %47, flags={}, aliasing=0, offset=40
  %48 = And %20, %19
  %49 = And %21, %19
  %50 = Or %48, %49
  Store %0, %50, flags={}, aliasing=0, offset=48
  %51 = And %24, %22
  %52 = And %23, %22
  %53 = Or %51, %52
  Store %0, %53, flags={}, aliasing=0, offset=56
  %54 = And %25, 15:Int32
  %55 = And %25, 240:Int32
  %56 = Or %54, %55
  Store %0, %56, flags={}, aliasing=0, offset=64
  %57 = And %26, %27
  %58 = And %28, %29
  %59 = Or %57, %58
  Store %0, %59, flags={}, aliasing=0, offset=72
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32, %28: Int32, %29: Int32):
  %30 = Or %2, %3
  %31 = And %1, %30
  Store %0, %31, flags={}, aliasing=0, offset=0
  %32 = Or %6, %5
  %33 = And %4, %32
  Store %0, %33, flags={}, aliasing=0, offset=8
  %34 = Or %8, %9
  %35 = And %7, %34
  Store %0, %35, flags={}, aliasing=0, offset=16
  %36 = Or %11, %12
  %37 = And %10, %36
  Store %0, %37, flags={}, aliasing=0, offset=24
  %38 = Or %15, %14
  %39 = And %13, %38
  Store %0, %39, flags={}, aliasing=0, offset=32
  %40 = Or %18, %17
  %41 = And %16, %40
  Store %0, %41, flags={}, aliasing=0, offset=40
  %42 = Or %20, %21
  %43 = And %19, %42
  Store %0, %43, flags={}, aliasing=0, offset=48
  %44 = Or %24, %23
  %45 = And %22, %44
  Store %0, %45, flags={}, aliasing=0, offset=56
  %46 = And %25, 255:Int32
  Store %0, %46, flags={}, aliasing=0, offset=64
  %47 = And %26, %27
  %48 = And %28, %29
  %49 = Or %47, %48
  Store %0, %49, flags={}, aliasing=0, offset=72
  Exit
}
)");
}

void test_fold_and_factoring() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32, %28: Int32, %29: Int32):
  %30 = Or %1, %2
  %31 = Or %1, %3
  %32 = And %30, %31
  Store %0, %32, flags={}, aliasing=0, offset=0
  %33 = Or %4, %6
  %34 = Or %4, %5
  %35 = And %33, %34
  Store %0, %35, flags={}, aliasing=0, offset=8
  %36 = Or %7, %8
  %37 = Or %9, %7
  %38 = And %36, %37
  Store %0, %38, flags={}, aliasing=0, offset=16
  %39 = Or %12, %10
  %40 = Or %10, %11
  %41 = And %39, %40
  Store %0, %41, flags={}, aliasing=0, offset=24
  %42 = Or %14, %13
  %43 = Or %13, %15
  %44 = And %42, %43
  Store %0, %44, flags={}, aliasing=0, offset=32
  %45 = Or %16, %18
  %46 = Or %17, %16
  %47 = And %45, %46
  Store %0, %47, flags={}, aliasing=0, offset=40
  %48 = Or %20, %19
  %49 = Or %21, %19
  %50 = And %48, %49
  Store %0, %50, flags={}, aliasing=0, offset=48
  %51 = Or %24, %22
  %52 = Or %23, %22
  %53 = And %51, %52
  Store %0, %53, flags={}, aliasing=0, offset=56
  %54 = Or %25, 15:Int32
  %55 = Or %25, 240:Int32
  %56 = And %54, %55
  Store %0, %56, flags={}, aliasing=0, offset=64
  %57 = Or %26, %27
  %58 = Or %28, %29
  %59 = And %57, %58
  Store %0, %59, flags={}, aliasing=0, offset=72
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32, %28: Int32, %29: Int32):
  %30 = And %2, %3
  %31 = Or %1, %30
  Store %0, %31, flags={}, aliasing=0, offset=0
  %32 = And %6, %5
  %33 = Or %4, %32
  Store %0, %33, flags={}, aliasing=0, offset=8
  %34 = And %8, %9
  %35 = Or %7, %34
  Store %0, %35, flags={}, aliasing=0, offset=16
  %36 = And %11, %12
  %37 = Or %10, %36
  Store %0, %37, flags={}, aliasing=0, offset=24
  %38 = And %15, %14
  %39 = Or %13, %38
  Store %0, %39, flags={}, aliasing=0, offset=32
  %40 = And %18, %17
  %41 = Or %16, %40
  Store %0, %41, flags={}, aliasing=0, offset=40
  %42 = And %20, %21
  %43 = Or %19, %42
  Store %0, %43, flags={}, aliasing=0, offset=48
  %44 = And %24, %23
  %45 = Or %22, %44
  Store %0, %45, flags={}, aliasing=0, offset=56
  Store %0, %25, flags={}, aliasing=0, offset=64
  %46 = Or %26, %27
  %47 = Or %28, %29
  %48 = And %46, %47
  Store %0, %48, flags={}, aliasing=0, offset=72
  Exit
}
)");
}

void check_fold_mixed_absorption(bool dual) {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, type, type});
    builder.move_to_end(block);
    for (bool constant : {false, true}) {
      Value* x1 = constant ? (Value*) builder.build_const(type, 7) : block->arg(0);
      Value* x2 = constant ? (Value*) builder.build_const(type, 7) : block->arg(0);
      if (constant) {
        unittest_assert(x1 != x2);
      }
      for (Value* z : {block->arg(1), block->arg(2)}) {
        for (bool swap_left : {false, true}) {
          for (bool swap_right : {false, true}) {
            Value* a = swap_left ? block->arg(1) : x1;
            Value* b = swap_left ? x1 : block->arg(1);
            Value* c = swap_right ? z : x2;
            Value* d = swap_right ? x2 : z;
            Value* left = dual ? (Value*) builder.build_or(a, b) : builder.build_and(a, b);
            Value* right = dual ? (Value*) builder.build_and(c, d) : builder.build_or(c, d);
            unittest_assert((dual ? builder.fold_and(left, right) : builder.fold_or(left, right)) == right);
            unittest_assert((dual ? builder.fold_and(right, left) : builder.fold_or(right, left)) == right);
          }
        }
      }
    }
    Value* left = dual ? (Value*) builder.build_or(block->arg(0), block->arg(1)) :
                         builder.build_and(block->arg(0), block->arg(1));
    Value* right = dual ? (Value*) builder.build_and(block->arg(2), block->arg(3)) :
                          builder.build_or(block->arg(2), block->arg(3));
    Value* unrelated = dual ? builder.fold_and(left, right) : builder.fold_or(left, right);
    unittest_assert(dual ? dynamic_cast<AndInst*>(unrelated) != nullptr :
                           dynamic_cast<OrInst*>(unrelated) != nullptr);
    unittest_assert(((Inst*) unrelated)->arg(0) == left);
    unittest_assert(((Inst*) unrelated)->arg(1) == right);
    Value* seven = builder.build_const(type, 7);
    Value* eight = builder.build_const(type, 8);
    left = dual ? (Value*) builder.build_or(block->arg(0), seven) : builder.build_and(block->arg(0), seven);
    right = dual ? (Value*) builder.build_and(block->arg(1), eight) : builder.build_or(block->arg(1), eight);
    unrelated = dual ? builder.fold_and(left, right) : builder.fold_or(left, right);
    unittest_assert(((Inst*) unrelated)->arg(0) == left);
    unittest_assert(((Inst*) unrelated)->arg(1) == right);
  }
}

void test_fold_and_mixed_absorption() {
  check_fold_mixed_absorption(true);
}

void test_fold_or_mixed_absorption() {
  check_fold_mixed_absorption(false);
}

void test_fold_and_xor_constant() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    for (uint64_t value : {uint64_t(0), uint64_t(1), uint64_t(3), uint64_t(0x5555555555555555),
                           uint64_t(1) << (type_width(type) - 1), type_mask(type)}) {
      Const* constant = builder.build_const(type, value);
      uint64_t complement = type_mask(type) ^ constant->value();
      for (bool swap_xor : {false, true}) {
        Value* xored = swap_xor ? builder.build_xor(constant, input) : builder.build_xor(input, constant);
        for (bool swap_and : {false, true}) {
          Value* result = swap_and ? builder.fold_and(input, xored) : builder.fold_and(xored, input);
          unittest_assert(result->type() == type);
          if (complement == 0) {
            check_const(result, type, 0);
          } else if (complement == type_mask(type)) {
            unittest_assert(result == input);
          } else {
            unittest_assert(dynamic_cast<AndInst*>(result));
            unittest_assert(((AndInst*) result)->arg(0) == input);
            Value* mask = ((AndInst*) result)->arg(1);
            check_const(mask, type, complement);
          }
        }
      }
    }
    Value* xored = builder.build_xor(input, builder.build_const(type, 1));
    Value* different = builder.fold_and(xored, block->arg(1));
    unittest_assert(dynamic_cast<AndInst*>(different));
    unittest_assert(((AndInst*) different)->arg(0) == xored);
    Value* variable_xor = builder.build_xor(input, block->arg(1));
    Value* variable_result = builder.fold_and(variable_xor, input);
    unittest_assert(dynamic_cast<AndInst*>(variable_result));
    unittest_assert(((AndInst*) variable_result)->arg(0) == variable_xor);
  }
}

void test_fold_and_xor_subset() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    for (Value* y : {(Value*) block->arg(1), (Value*) builder.build_const(type, 3)}) {
      for (bool swap_inner : {false, true}) {
        Value* subset = swap_inner ? builder.build_and(y, x) : builder.build_and(x, y);
        for (bool swap_xor : {false, true}) {
          Value* xored = swap_xor ? builder.build_xor(x, subset) : builder.build_xor(subset, x);
          for (bool swap_outer : {false, true}) {
            Value* result = swap_outer ? builder.fold_and(subset, xored) : builder.fold_and(xored, subset);
            check_const(result, type, 0);
          }
        }
      }
    }
    Const* constant_x = builder.build_const(type, 3);
    Const* equal_x = builder.build_const(type, 3);
    unittest_assert(constant_x != equal_x);
    for (bool swap_inner : {false, true}) {
      Value* constant_subset = swap_inner ? builder.build_and(block->arg(1), constant_x) :
                                           builder.build_and(constant_x, block->arg(1));
      Value* constant_xor = builder.build_xor(constant_subset, equal_x);
      Value* constant_result = builder.fold_and(constant_xor, constant_subset);
      check_const(constant_result, type, 0);
    }
    Value* subset = builder.build_and(x, block->arg(1));
    Value* unrelated = builder.build_xor(subset, block->arg(2));
    Value* different_xor = builder.fold_and(unrelated, subset);
    unittest_assert(dynamic_cast<AndInst*>(different_xor));
    unittest_assert(((AndInst*) different_xor)->arg(0) == unrelated);
    Value* xored = builder.build_xor(subset, x);
    Value* different_outer = builder.fold_and(xored, block->arg(2));
    unittest_assert(dynamic_cast<AndInst*>(different_outer));
    unittest_assert(((AndInst*) different_outer)->arg(0) == xored);
  }
}

void test_fold_and_absorption() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    for (Value* inner : {builder.build_or(x, y), builder.build_or(y, x)}) {
      unittest_assert(builder.fold_and(x, inner) == x);
      unittest_assert(builder.fold_and(inner, x) == x);
    }
    Value* unrelated = builder.build_or(y, builder.build_const(type, 1));
    unittest_assert(dynamic_cast<AndInst*>(builder.fold_and(x, unrelated)));
  }
}

void test_fold_and_complement_absorption() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32):
  %27 = Or %1, %2
  %28 = Xor %1, 4294967295:Int32
  %29 = And %27, %28
  Store %0, %29, flags={}, aliasing=0, offset=0
  %30 = Xor %3, 4294967295:Int32
  %31 = Or %3, %4
  %32 = And %30, %31
  Store %0, %32, flags={}, aliasing=0, offset=8
  %33 = Or %5, %6
  %34 = Xor %6, 4294967295:Int32
  %35 = And %33, %34
  Store %0, %35, flags={}, aliasing=0, offset=16
  %36 = Xor %8, 4294967295:Int32
  %37 = Or %7, %8
  %38 = And %36, %37
  Store %0, %38, flags={}, aliasing=0, offset=24
  %39 = Or %10, %9
  %40 = Xor %9, 4294967295:Int32
  %41 = And %39, %40
  Store %0, %41, flags={}, aliasing=0, offset=32
  %42 = Xor %11, 4294967295:Int32
  %43 = Or %12, %11
  %44 = And %42, %43
  Store %0, %44, flags={}, aliasing=0, offset=40
  %45 = Or %14, %13
  %46 = Xor %14, 4294967295:Int32
  %47 = And %45, %46
  Store %0, %47, flags={}, aliasing=0, offset=48
  %48 = Xor %16, 4294967295:Int32
  %49 = Or %16, %15
  %50 = And %48, %49
  Store %0, %50, flags={}, aliasing=0, offset=56
  %51 = Or %17, %18
  %52 = Xor %19, 4294967295:Int32
  %53 = And %51, %52
  Store %0, %53, flags={}, aliasing=0, offset=64
  %54 = Or %20, %21
  %55 = Xor %21, 1:Int32
  %56 = And %54, %55
  Store %0, %56, flags={}, aliasing=0, offset=72
  %57 = Or %23, %22
  %58 = Xor %24, 4294967295:Int32
  %59 = And %57, %58
  Store %0, %59, flags={}, aliasing=0, offset=80
  %60 = Or %26, %25
  %61 = Xor %26, 1:Int32
  %62 = And %60, %61
  Store %0, %62, flags={}, aliasing=0, offset=88
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32):
  %27 = Xor %1, 4294967295:Int32
  %28 = And %27, %2
  Store %0, %28, flags={}, aliasing=0, offset=0
  %29 = Xor %3, 4294967295:Int32
  %30 = And %29, %4
  Store %0, %30, flags={}, aliasing=0, offset=8
  %31 = Xor %6, 4294967295:Int32
  %32 = And %31, %5
  Store %0, %32, flags={}, aliasing=0, offset=16
  %33 = Xor %8, 4294967295:Int32
  %34 = And %33, %7
  Store %0, %34, flags={}, aliasing=0, offset=24
  %35 = Xor %9, 4294967295:Int32
  %36 = And %35, %10
  Store %0, %36, flags={}, aliasing=0, offset=32
  %37 = Xor %11, 4294967295:Int32
  %38 = And %37, %12
  Store %0, %38, flags={}, aliasing=0, offset=40
  %39 = Xor %14, 4294967295:Int32
  %40 = And %39, %13
  Store %0, %40, flags={}, aliasing=0, offset=48
  %41 = Xor %16, 4294967295:Int32
  %42 = And %41, %15
  Store %0, %42, flags={}, aliasing=0, offset=56
  %43 = Or %17, %18
  %44 = Xor %19, 4294967295:Int32
  %45 = And %43, %44
  Store %0, %45, flags={}, aliasing=0, offset=64
  %46 = Or %20, %21
  %47 = Xor %21, 1:Int32
  %48 = And %46, %47
  Store %0, %48, flags={}, aliasing=0, offset=72
  %49 = Or %23, %22
  %50 = Xor %24, 4294967295:Int32
  %51 = And %49, %50
  Store %0, %51, flags={}, aliasing=0, offset=80
  %52 = Or %26, %25
  %53 = Xor %26, 1:Int32
  %54 = And %52, %53
  Store %0, %54, flags={}, aliasing=0, offset=88
  Exit
}
)");
}

void test_fold_or_complement_absorption() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32):
  %27 = And %1, %2
  %28 = Xor %1, 4294967295:Int32
  %29 = Or %27, %28
  Store %0, %29, flags={}, aliasing=0, offset=0
  %30 = Xor %3, 4294967295:Int32
  %31 = And %3, %4
  %32 = Or %30, %31
  Store %0, %32, flags={}, aliasing=0, offset=8
  %33 = And %5, %6
  %34 = Xor %6, 4294967295:Int32
  %35 = Or %33, %34
  Store %0, %35, flags={}, aliasing=0, offset=16
  %36 = Xor %8, 4294967295:Int32
  %37 = And %7, %8
  %38 = Or %36, %37
  Store %0, %38, flags={}, aliasing=0, offset=24
  %39 = And %10, %9
  %40 = Xor %9, 4294967295:Int32
  %41 = Or %39, %40
  Store %0, %41, flags={}, aliasing=0, offset=32
  %42 = Xor %11, 4294967295:Int32
  %43 = And %12, %11
  %44 = Or %42, %43
  Store %0, %44, flags={}, aliasing=0, offset=40
  %45 = And %14, %13
  %46 = Xor %14, 4294967295:Int32
  %47 = Or %45, %46
  Store %0, %47, flags={}, aliasing=0, offset=48
  %48 = Xor %16, 4294967295:Int32
  %49 = And %16, %15
  %50 = Or %48, %49
  Store %0, %50, flags={}, aliasing=0, offset=56
  %51 = And %17, %18
  %52 = Xor %19, 4294967295:Int32
  %53 = Or %51, %52
  Store %0, %53, flags={}, aliasing=0, offset=64
  %54 = And %20, %21
  %55 = Xor %21, 1:Int32
  %56 = Or %54, %55
  Store %0, %56, flags={}, aliasing=0, offset=72
  %57 = And %23, %22
  %58 = Xor %24, 4294967295:Int32
  %59 = Or %57, %58
  Store %0, %59, flags={}, aliasing=0, offset=80
  %60 = And %26, %25
  %61 = Xor %26, 1:Int32
  %62 = Or %60, %61
  Store %0, %62, flags={}, aliasing=0, offset=88
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32):
  %27 = Xor %1, 4294967295:Int32
  %28 = Or %2, %27
  Store %0, %28, flags={}, aliasing=0, offset=0
  %29 = Xor %3, 4294967295:Int32
  %30 = Or %4, %29
  Store %0, %30, flags={}, aliasing=0, offset=8
  %31 = Xor %6, 4294967295:Int32
  %32 = Or %5, %31
  Store %0, %32, flags={}, aliasing=0, offset=16
  %33 = Xor %8, 4294967295:Int32
  %34 = Or %7, %33
  Store %0, %34, flags={}, aliasing=0, offset=24
  %35 = Xor %9, 4294967295:Int32
  %36 = Or %10, %35
  Store %0, %36, flags={}, aliasing=0, offset=32
  %37 = Xor %11, 4294967295:Int32
  %38 = Or %12, %37
  Store %0, %38, flags={}, aliasing=0, offset=40
  %39 = Xor %14, 4294967295:Int32
  %40 = Or %13, %39
  Store %0, %40, flags={}, aliasing=0, offset=48
  %41 = Xor %16, 4294967295:Int32
  %42 = Or %15, %41
  Store %0, %42, flags={}, aliasing=0, offset=56
  %43 = And %17, %18
  %44 = Xor %19, 4294967295:Int32
  %45 = Or %43, %44
  Store %0, %45, flags={}, aliasing=0, offset=64
  %46 = And %20, %21
  %47 = Xor %21, 1:Int32
  %48 = Or %46, %47
  Store %0, %48, flags={}, aliasing=0, offset=72
  %49 = And %23, %22
  %50 = Xor %24, 4294967295:Int32
  %51 = Or %49, %50
  Store %0, %51, flags={}, aliasing=0, offset=80
  %52 = And %26, %25
  %53 = Xor %26, 1:Int32
  %54 = Or %52, %53
  Store %0, %54, flags={}, aliasing=0, offset=88
  Exit
}
)");
}

void test_fold_or_absorption() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    for (Value* inner : {builder.build_and(x, y), builder.build_and(y, x)}) {
      unittest_assert(builder.fold_or(x, inner) == x);
      unittest_assert(builder.fold_or(inner, x) == x);
    }
    Value* unrelated = builder.build_and(y, builder.build_const(type, 1));
    unittest_assert(dynamic_cast<OrInst*>(builder.fold_or(x, unrelated)));
  }
}

void test_fold_or_negated_or_operand() {
  check_fold_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32):
  %28 = Or %1, %2
  %29 = Xor %28, 4294967295:Int32
  %30 = Or %1, %29
  Store %0, %30, flags={}, aliasing=0, offset=0
  %31 = Or %3, %4
  %32 = Xor %31, 4294967295:Int32
  %33 = Or %32, %3
  Store %0, %33, flags={}, aliasing=0, offset=8
  %34 = Or %5, %6
  %35 = Xor %34, 4294967295:Int32
  %36 = Or %6, %35
  Store %0, %36, flags={}, aliasing=0, offset=16
  %37 = Or %7, %8
  %38 = Xor %37, 4294967295:Int32
  %39 = Or %38, %8
  Store %0, %39, flags={}, aliasing=0, offset=24
  %40 = Or %10, %9
  %41 = Xor %40, 4294967295:Int32
  %42 = Or %9, %41
  Store %0, %42, flags={}, aliasing=0, offset=32
  %43 = Or %12, %11
  %44 = Xor %43, 4294967295:Int32
  %45 = Or %44, %11
  Store %0, %45, flags={}, aliasing=0, offset=40
  %46 = Or %14, %13
  %47 = Xor %46, 4294967295:Int32
  %48 = Or %14, %47
  Store %0, %48, flags={}, aliasing=0, offset=48
  %49 = Or %16, %15
  %50 = Xor %49, 4294967295:Int32
  %51 = Or %50, %16
  Store %0, %51, flags={}, aliasing=0, offset=56
  %52 = Or %17, %18
  %53 = Xor %52, 4294967295:Int32
  %54 = Or %53, %19
  Store %0, %54, flags={}, aliasing=0, offset=64
  %55 = Or %20, %21
  %56 = Xor %55, 1:Int32
  %57 = Or %20, %56
  Store %0, %57, flags={}, aliasing=0, offset=72
  %58 = Or %23, %22
  %59 = Xor %58, 4294967295:Int32
  %60 = Or %59, %24
  Store %0, %60, flags={}, aliasing=0, offset=80
  %61 = Or %26, %25
  %62 = Xor %61, 1:Int32
  %63 = Or %25, %62
  Store %0, %63, flags={}, aliasing=0, offset=88
  %64 = Or %27, %27
  %65 = Xor %64, 4294967295:Int32
  %66 = Or %27, %65
  Store %0, %66, flags={}, aliasing=0, offset=96
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Int32, %3: Int32, %4: Int32, %5: Int32, %6: Int32, %7: Int32, %8: Int32, %9: Int32, %10: Int32, %11: Int32, %12: Int32, %13: Int32, %14: Int32, %15: Int32, %16: Int32, %17: Int32, %18: Int32, %19: Int32, %20: Int32, %21: Int32, %22: Int32, %23: Int32, %24: Int32, %25: Int32, %26: Int32, %27: Int32):
  %28 = Xor %2, 4294967295:Int32
  %29 = Or %1, %28
  Store %0, %29, flags={}, aliasing=0, offset=0
  %30 = Xor %4, 4294967295:Int32
  %31 = Or %3, %30
  Store %0, %31, flags={}, aliasing=0, offset=8
  %32 = Xor %5, 4294967295:Int32
  %33 = Or %6, %32
  Store %0, %33, flags={}, aliasing=0, offset=16
  %34 = Xor %7, 4294967295:Int32
  %35 = Or %8, %34
  Store %0, %35, flags={}, aliasing=0, offset=24
  %36 = Xor %10, 4294967295:Int32
  %37 = Or %9, %36
  Store %0, %37, flags={}, aliasing=0, offset=32
  %38 = Xor %12, 4294967295:Int32
  %39 = Or %11, %38
  Store %0, %39, flags={}, aliasing=0, offset=40
  %40 = Xor %13, 4294967295:Int32
  %41 = Or %14, %40
  Store %0, %41, flags={}, aliasing=0, offset=48
  %42 = Xor %15, 4294967295:Int32
  %43 = Or %16, %42
  Store %0, %43, flags={}, aliasing=0, offset=56
  %44 = Or %17, %18
  %45 = Xor %44, 4294967295:Int32
  %46 = Or %45, %19
  Store %0, %46, flags={}, aliasing=0, offset=64
  %47 = Or %20, %21
  %48 = Xor %47, 1:Int32
  %49 = Or %20, %48
  Store %0, %49, flags={}, aliasing=0, offset=72
  %50 = Or %23, %22
  %51 = Xor %50, 4294967295:Int32
  %52 = Or %51, %24
  Store %0, %52, flags={}, aliasing=0, offset=80
  %53 = Or %26, %25
  %54 = Xor %53, 1:Int32
  %55 = Or %25, %54
  Store %0, %55, flags={}, aliasing=0, offset=88
  Store %0, 4294967295:Int32, flags={}, aliasing=0, offset=96
  Exit
}
)");
}

void test_fold_or_xor_operand() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* parameter = block->arg(1);
    Value* constant = builder.build_const(type, 1);
    for (Value* y : {parameter, constant}) {
      for (Value* inner : {builder.build_xor(x, y), builder.build_xor(y, x)}) {
        for (Value* repeated : {x, y}) {
          for (Value* result : {builder.fold_or(inner, repeated), builder.fold_or(repeated, inner)}) {
            if (type == Type::Bool && dynamic_cast<Const*>(y)) {
              unittest_assert(result == y);
            } else {
              unittest_assert(dynamic_cast<OrInst*>(result));
              OrInst* or_inst = (OrInst*) result;
              unittest_assert((or_inst->arg(0) == x && or_inst->arg(1) == y) ||
                              (or_inst->arg(0) == y && or_inst->arg(1) == x));
            }
          }
        }
        Value* unrelated = builder.fold_or(inner, block->arg(2));
        unittest_assert(dynamic_cast<OrInst*>(unrelated));
        OrInst* or_inst = (OrInst*) unrelated;
        unittest_assert(or_inst->arg(0) == inner && or_inst->arg(1) == block->arg(2));
      }
    }
  }
}

void test_fold_or_repeated_operand() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    for (Value* inner : {builder.build_or(x, y), builder.build_or(y, x)}) {
      for (Value* repeated : {x, y}) {
        unittest_assert(builder.fold_or(repeated, inner) == inner);
        unittest_assert(builder.fold_or(inner, repeated) == inner);
      }
      Value* unrelated = builder.fold_or(block->arg(2), inner);
      unittest_assert(dynamic_cast<OrInst*>(unrelated));
      unittest_assert(unrelated != inner);
    }
  }
}

void test_fold_and_repeated_operand() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type, type});
    builder.move_to_end(block);
    Value* x = block->arg(0);
    Value* y = block->arg(1);
    for (Value* inner : {builder.build_and(x, y), builder.build_and(y, x)}) {
      for (Value* repeated : {x, y}) {
        unittest_assert(builder.fold_and(repeated, inner) == inner);
        unittest_assert(builder.fold_and(inner, repeated) == inner);
      }
      Value* unrelated = builder.fold_and(block->arg(2), inner);
      unittest_assert(dynamic_cast<AndInst*>(unrelated));
      unittest_assert(unrelated != inner);
    }
  }
}

void check_fold_nested_truncations(bool inner_unsigned, bool outer_unsigned) {
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type intermediate : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
        if (type_width(source) <= type_width(intermediate) || type_width(intermediate) <= type_width(target)) {
          continue;
        }
        Context context;
        Allocator allocator;
        Section section(context, allocator);
        Builder builder(&section);
        Block* block = builder.build_block({source});
        builder.move_to_end(block);
        for (Value* input : {(Value*) block->arg(0), (Value*) builder.build_poison(source)}) {
          Value* inner = inner_unsigned ? (Value*) builder.build_resize_u(input, intermediate) :
                                                  builder.build_resize_x(input, intermediate);
          Value* result = outer_unsigned ? builder.fold_resize_u(inner, target) : builder.fold_resize_x(inner, target);
          unittest_assert(dynamic_cast<ResizeUInst*>(result));
          unittest_assert(result->type() == target);
          unittest_assert(((Inst*) result)->arg(0) == input);
        }
      }
    }
  }
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int32});
  builder.move_to_end(block);
  Value* inner = inner_unsigned ? (Value*) builder.build_resize_u(block->arg(0), Type::Int8) :
                                          builder.build_resize_x(block->arg(0), Type::Int8);
  Value* result = outer_unsigned ? builder.fold_resize_u(inner, Type::Int16) : builder.fold_resize_x(inner, Type::Int16);
  unittest_assert(((Inst*) result)->arg(0) == inner);
}

void test_fold_narrowing_resize_uu() {
  check_fold_nested_truncations(true, true);
}

void test_fold_narrowing_resize_ux() {
  check_fold_nested_truncations(true, false);
}

void test_fold_narrowing_resize_xu() {
  check_fold_nested_truncations(false, true);
}

void test_fold_nested_unsigned_resizes() {
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type intermediate : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
        if (source == intermediate || intermediate == target) {
          continue;
        }
        Context context;
        Allocator allocator;
        Section section(context, allocator);
        Builder builder(&section);
        Block* block = builder.build_block({source});
        builder.move_to_end(block);
        for (Value* input : {(Value*) block->arg(0), (Value*) builder.build_poison(source)}) {
          Value* inner = builder.build_resize_u(input, intermediate);
          Value* result = builder.fold_resize_u(inner, target);
          if (source == target && type_width(intermediate) < type_width(source)) {
            AndInst* masked = dynamic_cast<AndInst*>(result);
            unittest_assert(masked && masked->arg(0) == input);
            check_const(masked->arg(1), target, type_mask(intermediate));
            continue;
          }
          unittest_assert(dynamic_cast<ResizeUInst*>(result));
          unittest_assert(result->type() == target);
          bool widening = type_width(source) < type_width(intermediate) && type_width(intermediate) < type_width(target);
          bool narrowing = type_width(source) > type_width(intermediate) && type_width(intermediate) > type_width(target);
          Value* expected = widening || narrowing ? input : inner;
          unittest_assert(((ResizeUInst*) result)->arg(0) == expected);
        }
      }
    }
  }
}

void check_fold_extension_roundtrip(bool inner_unsigned) {
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type intermediate : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      if (source == intermediate) {
        continue;
      }
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({source});
      builder.move_to_end(block);
      for (Value* input : { (Value*) block->arg(0), (Value*) builder.build_poison(source) }) {
        Value* inner = inner_unsigned ? (Value*) builder.build_resize_u(input, intermediate) :
                                        builder.build_resize_x(input, intermediate);
        Value* result = builder.fold_resize_x(inner, source);
        unittest_assert(result->type() == source);
        if (type_width(source) < type_width(intermediate)) {
          unittest_assert(result == input);
        } else {
          unittest_assert(dynamic_cast<ResizeXInst*>(result));
          unittest_assert(((ResizeXInst*) result)->arg(0) == inner);
        }
      }
    }
  }
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Bool});
  builder.move_to_end(block);
  Value* inner = inner_unsigned ? (Value*) builder.build_resize_u(block->arg(0), Type::Int64) :
                                  builder.build_resize_x(block->arg(0), Type::Int64);
  Value* different_type = builder.fold_resize_x(inner, Type::Int32);
  unittest_assert(dynamic_cast<ResizeUInst*>(different_type));
  unittest_assert(((ResizeUInst*) different_type)->arg(0) == inner);
}

void test_fold_unsigned_extension_roundtrip() {
  check_fold_extension_roundtrip(true);
}

void test_fold_unspecified_extension_roundtrip() {
  check_fold_extension_roundtrip(false);
}

void test_fold_nested_narrowing_resize_x() {
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type intermediate : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
        if (source == intermediate || intermediate == target) {
          continue;
        }
        Context context;
        Allocator allocator;
        Section section(context, allocator);
        Builder builder(&section);
        Block* block = builder.build_block({source});
        builder.move_to_end(block);
        Value* input = block->arg(0);
        Value* inner = builder.build_resize_x(input, intermediate);
        Value* result = builder.fold_resize_x(inner, target);
        unittest_assert(result->type() == target);
        if (source == target && type_width(source) < type_width(intermediate)) {
          unittest_assert(result == input);
          continue;
        }
        unittest_assert(type_width(target) < type_width(intermediate) ?
                            dynamic_cast<ResizeUInst*>(result) != nullptr :
                            dynamic_cast<ResizeXInst*>(result) != nullptr);
        Value* expected = type_width(target) < type_width(intermediate) &&
                          type_width(intermediate) < type_width(source) ? input : inner;
        unittest_assert(((Inst*) result)->arg(0) == expected);
      }
    }
  }
}

void test_fold_resize_x_sign_bit() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    Value* shifted = builder.build_shr_u(input, builder.build_const(type, type_width(type) - 1));
    Value* result = builder.fold_resize_x(shifted, Type::Bool);
    unittest_assert(dynamic_cast<LtSInst*>(result));
    unittest_assert(dynamic_cast<LtSInst*>(builder.fold_resize_u(shifted, Type::Bool)));
    unittest_assert(((LtSInst*) result)->arg(0) == input);
    Value* zero = ((LtSInst*) result)->arg(1);
    check_const(zero, type, 0);
    unittest_assert(result->type() == Type::Bool);
  }
}

void test_fold_resize_x_sign_bit_negative() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({type, type});
    builder.move_to_end(block);
    Value* input = block->arg(0);
    for (uint64_t amount : {uint64_t(type_width(type) - 2), uint64_t(type_width(type)), uint64_t(type_width(type) + 1)}) {
      Value* shifted = builder.build_shr_u(input, builder.build_const(type, amount));
      Value* result = builder.fold_resize_x(shifted, Type::Bool);
      unittest_assert(dynamic_cast<ResizeUInst*>(result));
      unittest_assert(((ResizeUInst*) result)->arg(0) == shifted);
    }
    Value* variable_shift = builder.build_shr_u(input, block->arg(1));
    Value* variable_result = builder.fold_resize_x(variable_shift, Type::Bool);
    unittest_assert(dynamic_cast<ResizeUInst*>(variable_result));
    unittest_assert(((ResizeUInst*) variable_result)->arg(0) == variable_shift);
    Value* shifted = builder.build_shr_u(input, builder.build_const(type, type_width(type) - 1));
    Type target = type == Type::Int8 ? Type::Int16 : Type::Int8;
    Value* result = builder.fold_resize_x(shifted, target);
    unittest_assert(type_width(target) < type_width(type) ? dynamic_cast<ResizeUInst*>(result) != nullptr :
                                                          dynamic_cast<ResizeXInst*>(result) != nullptr);
    unittest_assert(((Inst*) result)->arg(0) == shifted);
    Value* signed_shift = builder.build_shr_s(input, builder.build_const(type, type_width(type) - 1));
    Value* signed_result = builder.fold_resize_x(signed_shift, Type::Bool);
    unittest_assert(dynamic_cast<ResizeUInst*>(signed_result));
    unittest_assert(((ResizeUInst*) signed_result)->arg(0) == signed_shift);
  }
}

void test_fold_masked_resize_roundtrip() {
  const uint64_t masks[] = {0, 1, 0x55, 0xff00, 0x123456789abcdef0,
                            uint64_t(1) << 63, ~uint64_t(0)};
  for (Type source : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type intermediate : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      if (source == intermediate) {
        continue;
      }
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({source, intermediate});
      builder.move_to_end(block);
      Value* x = block->arg(0);
      Value* resized = builder.build_resize_x(x, intermediate);
      Value* unsigned_resized = builder.build_resize_u(x, intermediate);
      for (uint64_t mask : masks) {
        Const* constant = builder.build_const(intermediate, mask & type_mask(intermediate));
        for (Value* masked : {builder.build_and(resized, constant), builder.build_and(constant, resized),
                             builder.build_and(unsigned_resized, constant),
                             builder.build_and(constant, unsigned_resized)}) {
          Value* result = builder.fold_resize_u(masked, source);
          uint64_t expected = mask & type_mask(intermediate) & type_mask(source);
          if (expected == 0) {
            check_const(result, source, 0);
          } else if (expected == type_mask(source)) {
            unittest_assert(result == x);
          } else {
            unittest_assert(dynamic_cast<AndInst*>(result));
            AndInst* and_inst = (AndInst*) result;
            unittest_assert(and_inst->arg(0) == x);
            check_const(and_inst->arg(1), source, expected);
          }
          unittest_assert(result->type() == source);
        }
      }
      Value* dynamic_mask = builder.build_and(resized, block->arg(1));
      Value* result = builder.fold_resize_u(dynamic_mask, source);
      unittest_assert(dynamic_cast<ResizeUInst*>(result));
      unittest_assert(((ResizeUInst*) result)->arg(0) == dynamic_mask);
    }
  }
}

void test_fold_masked_resize_without_roundtrip() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int32});
  builder.move_to_end(block);
  Value* resized = builder.build_resize_x(block->arg(0), Type::Int8);
  Value* masked = builder.build_and(resized, builder.build_const(Type::Int8, 7));
  Value* result = builder.fold_resize_u(masked, Type::Int64);
  unittest_assert(dynamic_cast<ResizeUInst*>(result));
  unittest_assert(((ResizeUInst*) result)->arg(0) == masked);
}

void check_cse_operand_order(const std::string& opcode, Type type,
                             bool commutative, bool constant = false) {
  Context context;
  Allocator allocator;
  std::ostringstream text;
  text << "section {\nb0(%0: Ptr, %1: " << type << ", %2: " << type << "):\n";
  std::string rhs = constant ? "1:" + std::string(to_string(type)) : "%2";
  text << "  %3 = " << opcode << " %1, " << rhs << "\n";
  text << "  %4 = " << opcode << " " << rhs << ", %1\n";
  text << "  Store %0, %3, flags={}, aliasing=0, offset=0\n";
  text << "  Store %0, %4, flags={}, aliasing=0, offset=8\n  Exit\n}\n";
  std::istringstream stream(text.str());
  Section* section = SectionReader<Builder>::read_section(context, allocator, stream);
  std::vector<StoreInst*> outputs;
  for (Inst* inst : *section->entry()) {
    if (dynmatch(StoreInst, store, inst)) {
      outputs.push_back(store);
    }
  }
  Inst* first = (Inst*) outputs.at(0)->value();
  Inst* second = (Inst*) outputs.at(1)->value();
  unittest_assert(first->is_commutative() == commutative);
  unittest_assert(second->is_commutative() == commutative);
  Value* left = first->arg(0);
  Value* right = first->arg(1);
  unittest_assert(!first->equals(second));
  if (!constant) {
    unittest_assert((first->hash() == second->hash()) == commutative);
  }
  unittest_assert(!section->verify(std::cout));
  CommonSubexprElim::run(section);
  unittest_assert(!section->verify(std::cout));
  unittest_assert((outputs.at(0)->value() == outputs.at(1)->value()) == commutative);
  unittest_assert(first->arg(0) == left && first->arg(1) == right);
  unittest_assert(!first->equals(second));
  delete section;
}

void test_cse_commutative_operands() {
  for (const std::string& opcode : {"Add", "Mul", "MulHighU", "And", "Or", "Xor", "Eq"}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      check_cse_operand_order(opcode, type, true);
      check_cse_operand_order(opcode, type, true, true);
    }
  }
  for (const std::string& opcode : {"And", "Or", "Xor", "Eq"}) {
    check_cse_operand_order(opcode, Type::Bool, true);
    check_cse_operand_order(opcode, Type::Bool, true, true);
  }
  check_cse_operand_order("Eq", Type::Ptr, true);
}

void test_cse_ordered_operands() {
  for (const std::string& opcode : {"Sub", "DivS", "DivU", "ModS", "ModU",
                                   "Shl", "ShrS", "ShrU", "LtS", "LtU"}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      check_cse_operand_order(opcode, type, false);
      check_cse_operand_order(opcode, type, false, true);
    }
  }
  for (const std::string& opcode : {"AddF", "SubF", "MulF", "DivF", "LtFO", "LtFU"}) {
    for (Type type : {Type::Float32, Type::Float64}) {
      check_cse_operand_order(opcode, type, false);
    }
  }
}

void test_cse_commutative_after_substitution() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* entry = builder.build_block({Type::Ptr, Type::Int32, Type::Int32});
  builder.move_to_end(entry);
  Value* x = entry->arg(1);
  Value* y = entry->arg(2);
  Value* a = builder.build_add(x, y);
  Value* b = builder.build_add(y, x);
  Value* first = builder.build_xor(a, x);
  Value* second = builder.build_xor(x, b);
  StoreInst* output1 = builder.build_store(entry->arg(0), first, AliasingGroup(0), 0);
  StoreInst* output2 = builder.build_store(entry->arg(0), second, AliasingGroup(0), 8);
  builder.build_exit();
  section.order_blocks(BlockOrdering::Dominator);
  CommonSubexprElim::run(&section);
  unittest_assert(!section.verify(std::cout));
  unittest_assert(output1->value() == output2->value());
}

void test_rule_dsl_builder_integration() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int8, Type::Int8, Type::Bool, Type::Ptr});
  builder.move_to_end(block);
  Value* x = block->arg(0);
  Value* y = block->arg(1);
  Value* cond = block->arg(2);
  Value* pointer = block->arg(3);
  Value* inner = builder.build_xor(x, y);
  unittest_assert(builder.fold_xor(inner, y) == x);
  TraceBuilder trace(&section);
  trace.move_to_end(block);
  unittest_assert(trace.build_xor(inner, y) == x);
  unittest_assert(trace.build_select(cond, pointer, pointer) == pointer);
  Const* pointer_eq = dynamic_cast<Const*>(builder.fold_eq(pointer, pointer));
  unittest_assert(pointer_eq && pointer_eq->type() == Type::Bool && pointer_eq->value() == 1);
  Value* selected = builder.build_select(cond, builder.build_const(Type::Int8, 3),
                                       builder.build_const(Type::Int8, 5));
  SelectInst* sum = dynamic_cast<SelectInst*>(trace.build_add(selected, builder.build_const(Type::Int8, 2)));
  unittest_assert(sum && sum->cond() == cond);
  Const* true_value = dynamic_cast<Const*>(sum->arg(1));
  Const* false_value = dynamic_cast<Const*>(sum->arg(2));
  unittest_assert(true_value && true_value->value() == 5);
  unittest_assert(false_value && false_value->value() == 7);
  SelectInst* reversed_sum = dynamic_cast<SelectInst*>(builder.fold_add(builder.build_const(Type::Int8, 2), selected));
  unittest_assert(reversed_sum && reversed_sum->cond() == cond);
  unittest_assert(builder.is_always_equal(reversed_sum->arg(1), true_value));
  unittest_assert(builder.is_always_equal(reversed_sum->arg(2), false_value));
  for (Type type : {Type::Float32, Type::Float64, Type::Ptr}) {
    Value* value = builder.build_poison(type);
    unittest_assert(builder.fold_select(cond, value, value) == value);
    unittest_assert(builder.fold_select(builder.build_const(Type::Bool, 1), value,
                                        builder.build_const(type, 0)) == value);
    Const* equal = dynamic_cast<Const*>(builder.fold_eq(value, value));
    unittest_assert(equal && equal->value() == 1);
  }
  for (bool unspecified : {false, true}) {
    Value* resized = unspecified ? builder.fold_resize_x(selected, Type::Int64)
                                : builder.fold_resize_u(selected, Type::Int64);
    SelectInst* resized_select = dynamic_cast<SelectInst*>(resized);
    unittest_assert(resized_select && resized_select->cond() == cond);
    unittest_assert(resized_select->type() == Type::Int64);
    unittest_assert(builder.is_always_equal(resized_select->arg(1), builder.build_const(Type::Int64, 3)));
    unittest_assert(builder.is_always_equal(resized_select->arg(2), builder.build_const(Type::Int64, 5)));
  }
  Const* widened = dynamic_cast<Const*>(builder.fold_resize_x(builder.build_const(Type::Int8, 255), Type::Int64));
  unittest_assert(widened && widened->type() == Type::Int64 && widened->value() == 255);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void check_fold_constant_select(Value* result, Value* cond, Type type, uint64_t t, uint64_t f) {
  t &= type_mask(type);
  f &= type_mask(type);
  if (result == cond) {
    unittest_assert(type == Type::Bool && t == 1 && f == 0);
  } else if (is_not(result) && is_not(result)->arg(0) == cond) {
    unittest_assert(type == Type::Bool && t == 0 && f == 1);
  } else if (dynamic_cast<Const*>(result)) {
    check_const(result, type, t);
    unittest_assert(t == f);
  } else {
    SelectInst* select = dynamic_cast<SelectInst*>(result);
    unittest_assert(select && select->cond() == cond && select->type() == type);
    check_const(select->arg(1), type, t);
    check_const(select->arg(2), type, f);
  }
}

void test_fold_select_equal_arms() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int32, Type::Int32});
  builder.move_to_end(block);
  Value* x = block->arg(0);
  Value* y = block->arg(1);
  for (bool reversed : {false, true}) {
    Value* cond = builder.build_eq(reversed ? y : x, reversed ? x : y);
    unittest_assert(builder.fold_select(cond, x, y) == y);
    unittest_assert(builder.fold_select(cond, y, x) == x);
  }
  Value* zero = builder.build_const(Type::Int32, 0);
  check_const(builder.fold_select(builder.build_eq(x, zero), x, zero), Type::Int32, 0);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void test_fold_rotate_patterns() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Type type = Type::Int32;
  Block* block = builder.build_block({type, type, type});
  builder.move_to_end(block);
  Value* x = block->arg(0);
  Value* y = block->arg(1);
  Value* k = block->arg(2);
  Value* zero = builder.build_const(type, 0);
  Value* ones = builder.build_const(type, UINT32_MAX);
  Value* k_zero = builder.build_eq(k, zero);
  Value* three = builder.build_const(type, 3);
  Value* twenty = builder.build_const(type, 20);
  for (bool left : {true, false}) {
    auto rotate = left ? &Builder::fold_rot_l : &Builder::fold_rot_r;
    auto inverse = left ? &Builder::fold_rot_r : &Builder::fold_rot_l;
    Value* rotated = (builder.*rotate)(x, k);
    unittest_assert((builder.*inverse)(rotated, k) == x);
    unittest_assert(builder.fold_select(k_zero, x, rotated) == rotated);
    unittest_assert(builder.fold_select(builder.build_xor(k_zero, builder.build_const(Type::Bool, 1)), rotated, x) == rotated);
    check_const((builder.*rotate)(zero, k), type, 0);
    check_const((builder.*rotate)(ones, k), type, UINT32_MAX);

    Inst* compared = dynamic_cast<EqInst*>(builder.fold_eq(rotated, (builder.*rotate)(y, k)));
    unittest_assert(compared && compared->arg(0) == x && compared->arg(1) == y);
    compared = dynamic_cast<EqInst*>(builder.fold_eq(rotated, zero));
    unittest_assert(compared && compared->arg(0) == x && compared->arg(1) == zero);

    Value* complemented = (builder.*rotate)(builder.build_xor(x, ones), k);
    Inst* result = dynamic_cast<Inst*>(builder.fold_xor(complemented, ones));
    unittest_assert(result && result->arg(0) == x && result->arg(1) == k);
    Value* inner = (builder.*rotate)(x, twenty);
    result = dynamic_cast<Inst*>((builder.*rotate)(inner, twenty));
    unittest_assert(result && result->arg(0) == x);
    check_const(result->arg(1), type, 8);
    result = dynamic_cast<Inst*>((builder.*inverse)(inner, three));
    unittest_assert(result && result->arg(0) == x);
    check_const(result->arg(1), type, 15);
  }

  Value* high = builder.build_shl(x, three);
  Value* low = builder.build_shr_u(x, builder.build_const(type, 29));
  for (bool swapped : {false, true}) {
    auto* result = dynamic_cast<RotLInst*>(builder.fold_or(swapped ? low : high, swapped ? high : low));
    unittest_assert(result && result->arg(0) == x && result->arg(1) == three);
  }
  unittest_assert(dynamic_cast<OrInst*>(builder.fold_or(high, builder.build_shr_u(x, three))));
  builder.build_exit();
  unittest_assert(!section.verify(std::cerr));
}

void test_fold_shift_zero_value() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int32});
  builder.move_to_end(block);
  Value* zero = builder.build_const(Type::Int32, 0);
  Value* shift = block->arg(0);
  check_const(builder.fold_shl(zero, shift), Type::Int32, 0);
  check_const(builder.fold_shr_u(zero, shift), Type::Int32, 0);
  check_const(builder.fold_shr_s(zero, shift), Type::Int32, 0);
  builder.build_exit();
  unittest_assert(!section.verify(std::cout));
}

void test_fold_constant_select_propagation() {
  for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Bool, Type::Bool});
    builder.move_to_end(block);
    Value* cond = block->arg(0);
    Value* other_cond = block->arg(1);
    uint64_t mask = type_mask(type);
    Value* left = builder.build_select(cond, builder.build_const(type, mask), builder.build_const(type, 5));
    Value* right = builder.build_select(cond, builder.build_const(type, 3), builder.build_const(type, 9));
    Value* unrelated = builder.build_select(other_cond, builder.build_const(type, 3), builder.build_const(type, 9));
    Value* constant = builder.build_const(type, 7);
    for (bool reversed : {false, true}) {
      Value* a = reversed ? constant : left;
      Value* b = reversed ? left : constant;
      check_fold_constant_select(builder.fold_and(a, b), cond, type, mask & 7, 5 & 7);
      check_fold_constant_select(builder.fold_or(a, b), cond, type, mask | 7, 5 | 7);
      check_fold_constant_select(builder.fold_xor(a, b), cond, type, mask ^ 7, 5 ^ 7);
      check_fold_constant_select(builder.fold_eq(a, b), cond, Type::Bool, mask == (7 & mask),
                                (5 & mask) == (7 & mask));
      if (type != Type::Bool) {
        check_fold_constant_select(builder.fold_add(a, b), cond, type, mask + 7, 12);
        check_fold_constant_select(builder.fold_sub(a, b), cond, type,
                                  reversed ? 7 - mask : mask - 7, reversed ? 2 : uint64_t(5) - 7);
        check_fold_constant_select(builder.fold_mul(a, b), cond, type, mask * 7, 35);
        check_fold_constant_select(builder.fold_mul_high_u(a, b), cond, type,
                                  uint64_t((__uint128_t(mask) * 7) >> type_width(type)),
                                  uint64_t((__uint128_t(5) * 7) >> type_width(type)));
        check_fold_constant_select(builder.fold_lt_u(a, b), cond, Type::Bool,
                                  reversed ? 7 < mask : mask < 7, reversed ? 7 < 5 : 5 < 7);
      }
    }
    check_fold_constant_select(builder.fold_and(left, right), cond, type, mask & 3, 5 & 9);
    check_fold_constant_select(builder.fold_or(left, right), cond, type, mask | 3, 5 | 9);
    check_fold_constant_select(builder.fold_xor(left, right), cond, type, mask ^ 3, 5 ^ 9);
    check_fold_constant_select(builder.fold_eq(left, right), cond, Type::Bool, mask == (3 & mask),
                              (5 & mask) == (9 & mask));
    check_fold_constant_select(builder.fold_eq(left, builder.build_const(type, 5)), cond,
                              Type::Bool, mask == (5 & mask), 1);
    for (Type target : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      check_fold_constant_select(builder.fold_resize_u(left, target), cond, target, mask, 5 & mask);
      check_fold_constant_select(builder.fold_resize_x(left, target), cond, target, mask, 5 & mask);
    }
    if (type != Type::Bool) {
      check_fold_constant_select(builder.fold_add(left, right), cond, type, mask + 3, 14);
      check_fold_constant_select(builder.fold_sub(left, right), cond, type, mask - 3, uint64_t(5) - 9);
      check_fold_constant_select(builder.fold_mul(left, right), cond, type, mask * 3, 45);
      check_fold_constant_select(builder.fold_mul_high_u(left, right), cond, type,
                                uint64_t((__uint128_t(mask) * 3) >> type_width(type)),
                                uint64_t((__uint128_t(5) * 9) >> type_width(type)));
      check_fold_constant_select(builder.fold_bit_reverse(left), cond, type,
                                metajit::bit_reverse(type, mask), metajit::bit_reverse(type, 5));
      check_fold_constant_select(builder.fold_lt_u(left, right), cond, Type::Bool, mask < 3, 5 < 9);
      Value* one = builder.build_const(type, 1);
      uint64_t last = type_width(type) - 1;
      Value* counts = builder.build_select(cond, one, builder.build_const(type, last));
      check_fold_constant_select(builder.fold_shl(left, one), cond, type, mask << 1, 5 << 1);
      check_fold_constant_select(builder.fold_shr_u(left, one), cond, type, mask >> 1, 5 >> 1);
      check_fold_constant_select(builder.fold_rot_l(left, one), cond, type, mask, 10);
      check_fold_constant_select(builder.fold_rot_r(left, one), cond, type, mask,
                                 metajit::rotate_left(type, 5, last));
      check_fold_constant_select(builder.fold_rot_l(left, counts), cond, type, mask,
                                 metajit::rotate_left(type, 5, last));
      check_fold_constant_select(builder.fold_rot_r(left, counts), cond, type, mask, 10);
      check_fold_constant_select(builder.fold_rot_l(constant, counts), cond, type, 14,
                                 metajit::rotate_left(type, 7, last));
      check_fold_constant_select(builder.fold_rot_r(constant, counts), cond, type,
                                 metajit::rotate_left(type, 7, uint64_t(-1)), 14);
      check_fold_constant_select(builder.fold_shl(constant, counts), cond, type, 7 << 1, uint64_t(7) << last);
      check_fold_constant_select(builder.fold_shr_u(constant, counts), cond, type, 7 >> 1, uint64_t(7) >> last);
      check_fold_constant_select(builder.fold_shl(left, counts), cond, type, mask << 1, uint64_t(5) << last);
      check_fold_constant_select(builder.fold_shr_u(left, counts), cond, type, mask >> 1, uint64_t(5) >> last);
      for (uint64_t invalid : {uint64_t(type_width(type)), uint64_t(64), type_mask(type)}) {
        Value* amount = builder.build_const(type, invalid);
        Value* bad_counts = builder.build_select(cond, one, amount);
        unittest_assert(dynamic_cast<ShlInst*>(builder.fold_shl(left, amount)));
        unittest_assert(dynamic_cast<ShrUInst*>(builder.fold_shr_u(left, amount)));
        unittest_assert(dynamic_cast<RotLInst*>(builder.fold_rot_l(constant, bad_counts)));
        unittest_assert(dynamic_cast<RotLInst*>(builder.fold_rot_l(left, amount)));
        unittest_assert(dynamic_cast<RotLInst*>(builder.fold_rot_l(left, bad_counts)));
        unittest_assert(dynamic_cast<RotRInst*>(builder.fold_rot_r(constant, bad_counts)));
        unittest_assert(dynamic_cast<RotRInst*>(builder.fold_rot_r(left, amount)));
        unittest_assert(dynamic_cast<RotRInst*>(builder.fold_rot_r(left, bad_counts)));
        unittest_assert(dynamic_cast<ShlInst*>(builder.fold_shl(constant, bad_counts)));
        unittest_assert(dynamic_cast<ShrUInst*>(builder.fold_shr_u(constant, bad_counts)));
        unittest_assert(dynamic_cast<ShlInst*>(builder.fold_shl(left, bad_counts)));
        unittest_assert(dynamic_cast<ShrUInst*>(builder.fold_shr_u(left, bad_counts)));
      }
      unittest_assert(dynamic_cast<AddInst*>(builder.fold_add(left, unrelated)));
      unittest_assert(dynamic_cast<SubInst*>(builder.fold_sub(left, unrelated)));
      unittest_assert(dynamic_cast<RotRInst*>(builder.fold_rot_r(left, unrelated)));
      unittest_assert(dynamic_cast<RotLInst*>(builder.fold_rot_l(left, unrelated)));
      unittest_assert(dynamic_cast<MulInst*>(builder.fold_mul(left, unrelated)));
      unittest_assert(dynamic_cast<AndInst*>(builder.fold_and(left, unrelated)));
      unittest_assert(dynamic_cast<OrInst*>(builder.fold_or(left, unrelated)));
      unittest_assert(dynamic_cast<XorInst*>(builder.fold_xor(left, unrelated)));
    }
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_fold_non_integer_select_equality() {
  for (Type type : {Type::Ptr, Type::Float32, Type::Float64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Bool, Type::Bool, type});
    builder.move_to_end(block);
    Value* cond = block->arg(0);
    Value* three = builder.build_const(type, 3);
    Value* five = builder.build_const(type, 5);
    Value* seven = builder.build_const(type, 7);
    Value* left = builder.build_select(cond, three, five);
    Value* right = builder.build_select(cond, three, seven);
    Value* unrelated = builder.build_select(block->arg(1), three, seven);
    Value* nonconstant = builder.build_select(cond, three, block->arg(2));
    check_fold_constant_select(builder.fold_eq(left, five), cond, Type::Bool, 0, 1);
    check_fold_constant_select(builder.fold_eq(five, left), cond, Type::Bool, 0, 1);
    check_fold_constant_select(builder.fold_eq(left, right), cond, Type::Bool, 1, 0);
    check_fold_constant_select(builder.fold_eq(right, left), cond, Type::Bool, 1, 0);
    unittest_assert(dynamic_cast<EqInst*>(builder.fold_eq(left, unrelated)));
    unittest_assert(dynamic_cast<EqInst*>(builder.fold_eq(nonconstant, five)));
    unittest_assert(dynamic_cast<EqInst*>(builder.fold_eq(block->arg(2), right)));
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
  }
}

void test_rule_dsl_known_select() {
  for (bool trace : {false, true}) {
    for (Type type : {Type::Bool, Type::Int8, Type::Int16, Type::Int32, Type::Int64,
                      Type::Float32, Type::Float64, Type::Ptr}) {
      if (trace && type == Type::Ptr) {
        continue;
      }
      for (bool taken : {false, true}) {
        Context context;
        Allocator allocator;
        Section section(context, allocator);
        Builder builder(&section);
        Block* block = builder.build_block({Type::Ptr, type, Type::Bool});
        builder.move_to_end(block);
        Value* x = block->arg(1);
        Value* c = block->arg(2);
        Value* condition = taken ? (Value*) builder.build_or(c, builder.build_const(Type::Bool, 1)) :
                                  (Value*) builder.build_and(c, builder.build_const(Type::Bool, 0));
        Value* poison = builder.build_poison(type);
        SelectInst* select = builder.build_select(condition, taken ? x : poison, taken ? poison : x);
        StoreInst* store = builder.build_store(block->arg(0), select, 0, 0);
        builder.build_exit();
        section.order_blocks(BlockOrdering::Dominator);
        section.autoname();
        builder.set_next_name();
        KnownBits facts(&section);
        size_t before = builder.next_name();
        unittest_assert(builder.try_simplify(select, facts.view()) == (is_int_or_bool(type) ? x : nullptr));
        unittest_assert(builder.next_name() == before);
        if (trace) {
          Chain chain;
          chain.add(block);
          SimplifyTrace::run(&section, &chain);
        } else {
          Simplify::run(&section, 2);
        }
        unittest_assert(store->value() == x);
        unittest_assert(!section.verify(std::cout));
        uint64_t output = 0;
        uint64_t input = type == Type::Bool ? 1 : 42;
        Interpreter interpreter(&section, {Interpreter::Bits::constant(&output),
                                Interpreter::Bits::constant(type, input), Interpreter::Bits::constant(false)});
        unittest_assert(interpreter.run() == Interpreter::Event::Exit);
        unittest_assert(output == input);
      }
    }
  }
}

void test_rule_dsl_known_resize_roundtrip() {
  for (bool trace : {false, true}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      for (Type narrow : {Type::Bool, Type::Int8, Type::Int16, Type::Int32}) {
        if (type_width(narrow) >= type_width(type)) {
          continue;
        }
        for (size_t kind = 0; kind < 3; kind++) {
          Context context;
          Allocator allocator;
          Section section(context, allocator);
          Builder builder(&section);
          Block* block = builder.build_block({Type::Ptr, type});
          builder.move_to_end(block);
          Value* masked = builder.build_and(block->arg(1), builder.build_const(type, type_mask(narrow)));
          Value* inner = kind == 0 ? (Value*) builder.build_resize_x(masked, narrow) :
                        kind == 1 ? (Value*) builder.build_resize_u(masked, narrow) :
                                    (Value*) builder.build_resize_s(masked, narrow);
          StoreInst* store = builder.build_store(block->arg(0), builder.build_resize_u(inner, type), 0, 0);
          builder.build_exit();
          section.order_blocks(BlockOrdering::Dominator);
          section.autoname();
          if (trace) {
            Chain chain;
            chain.add(block);
            SimplifyTrace::run(&section, &chain);
          } else {
            Simplify::run(&section, 2);
          }
          unittest_assert(store->value() == masked);
          unittest_assert(!section.verify(std::cout));
          for (uint64_t input : {uint64_t(0), uint64_t(1), type_mask(type)}) {
            uint64_t output = 0;
            Interpreter interpreter(&section, {Interpreter::Bits::constant(&output),
                                    Interpreter::Bits::constant(type, input)});
            unittest_assert(interpreter.run() == Interpreter::Event::Exit);
            unittest_assert(output == (input & type_mask(narrow)));
          }
        }
      }
    }
  }
}

void test_rule_dsl_known_bits() {
  for (bool trace : {false, true}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({Type::Ptr, type, type});
      builder.move_to_end(block);
      Value* x = block->arg(1);
      Value* y = block->arg(2);
      Const* one = builder.build_const(type, 1);
      Const* other_bits = builder.build_const(type, type_mask(type) ^ 1);
      Value* low = builder.build_and(x, one);
      Value* high = builder.build_and(y, other_bits);
      StoreInst* added = builder.build_store(block->arg(0), builder.build_add(low, high), 0, 0);
      StoreInst* subtracted = builder.build_store(block->arg(0),
                                   builder.build_sub(builder.build_or(low, high), high), 0, 8);
      Value* set = builder.build_or(x, one);
      StoreInst* cleared = builder.build_store(block->arg(0), builder.build_xor(set, one), 0, 16);
      StoreInst* disjoint = builder.build_store(block->arg(0),
                                 builder.build_and(builder.build_or(x, high), low), 0, 24);
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      section.autoname();
      if (trace) {
        Chain chain;
        chain.add(block);
        SimplifyTrace::run(&section, &chain);
      } else {
        Simplify::run(&section, 2);
      }
      OrInst* combined = dynamic_cast<OrInst*>(added->value());
      unittest_assert(combined && combined->arg(0) == low && combined->arg(1) == high);
      unittest_assert(subtracted->value() == low);
      unittest_assert(dynamic_cast<AndInst*>(cleared->value()));
      unittest_assert(!section.verify(std::cout));
      for (uint64_t input : {uint64_t(0), uint64_t(1), type_mask(type)}) {
        uint64_t output[4] = {};
        Interpreter interpreter(&section, {Interpreter::Bits::constant(output),
                                Interpreter::Bits::constant(type, input), Interpreter::Bits::constant(type, 42)});
        unittest_assert(interpreter.run() == Interpreter::Event::Exit);
        unittest_assert(output[0] == ((input & 1) | 42));
        unittest_assert(output[1] == (input & 1));
        unittest_assert(output[2] == (input & (type_mask(type) ^ 1)));
        unittest_assert(output[3] == (input & 1));
      }
    }
  }
}

void check_rule_dsl_single_use(bool trace) {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (size_t mode = 0; mode < 4; mode++) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({Type::Ptr, type});
      builder.move_to_end(block);
      Value* x = block->arg(1);
      Value* one = builder.build_const(type, 1);
      Value* shift = builder.build_const(type, 3);
      Inst* inner = builder.build_or(x, one);
      Value* operand = inner;
      if (mode == 2) {
        builder.build_xor(inner, x);
      }
      if (mode == 3) {
        operand = builder.build_resize_u(inner, type);
      }
      StoreInst* extra = nullptr;
      if (mode == 1 || mode == 3) {
        extra = builder.build_store(block->arg(0), operand, 0, 8);
      }
      Inst* root = builder.build_shl(operand, shift);
      StoreInst* output = builder.build_store(block->arg(0), root, 0, 0);
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      section.autoname();
      unittest_assert(!section.verify(std::cout));
      if (trace) {
        Chain chain;
        chain.add(block);
        SimplifyTrace::run(&section, &chain);
      } else {
        Simplify::run(&section, 1);
      }
      if (mode == 0 || mode == 2) {
        OrInst* result = dynamic_cast<OrInst*>(output->value());
        unittest_assert(result);
        ShlInst* shifted = dynamic_cast<ShlInst*>(result->arg(0));
        unittest_assert(shifted && shifted->arg(0) == x);
        check_const(result->arg(1), type, 8);
      } else {
        unittest_assert(output->value() == root);
        unittest_assert(root->arg(0) == inner);
        unittest_assert(extra->value() == inner);
      }
      DeadCodeElim::run(&section);
      unittest_assert(!section.verify(std::cout));
      for (uint64_t input : {uint64_t(0), uint64_t(1), uint64_t(42), type_mask(type)}) {
        uint64_t values[2] = {};
        Interpreter interpreter(&section, {Interpreter::Bits::constant(values),
                                 Interpreter::Bits::constant(type, input)});
        unittest_assert(interpreter.run() == Interpreter::Event::Exit);
        unittest_assert(values[0] == (((input | 1) << 3) & type_mask(type)));
        if (extra) {
          unittest_assert(values[1] == (input | 1));
        }
      }
    }
  }
}

void test_rule_dsl_single_use() {
  check_rule_dsl_single_use(false);
}

void test_rule_dsl_single_use_trace() {
  check_rule_dsl_single_use(true);
}

void test_rule_dsl_redundant_constants() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (bool is_or : {false, true}) {
      for (bool inner_swapped : {false, true}) {
        for (bool outer_swapped : {false, true}) {
          Context context;
          Allocator allocator;
          Section section(context, allocator);
          Builder builder(&section);
          Block* block = builder.build_block({type});
          builder.move_to_end(block);
          Value* x = block->arg(0);
          Value* c1 = builder.build_const(type, 5);
          Value* c2 = builder.build_const(type, is_or ? 1 : 7);
          Value* left = inner_swapped ? c1 : x;
          Value* right = inner_swapped ? x : c1;
          Inst* inner = is_or ? (Inst*) builder.build_or(left, right) : builder.build_and(left, right);
          left = outer_swapped ? c2 : inner;
          right = outer_swapped ? inner : c2;
          size_t before = builder.next_name();
          Value* result = is_or ? builder.fold_or(left, right) : builder.fold_and(left, right);
          unittest_assert(result == inner);
          unittest_assert(builder.next_name() == before);
          Inst* root = is_or ? (Inst*) builder.build_or(left, right) : builder.build_and(left, right);
          before = builder.next_name();
          unittest_assert(builder.try_simplify(root) == inner);
          unittest_assert(builder.next_name() == before);
          Value* changed = builder.build_const(type, is_or ? 2 : 1);
          result = is_or ? builder.fold_or(inner, changed) : builder.fold_and(inner, changed);
          Inst* combined = dynamic_cast<Inst*>(result);
          unittest_assert(combined && combined != inner && combined->arg(0) == x);
          check_const(combined->arg(1), type, is_or ? 7 : 1);
        }
      }
    }
  }
}

void test_rule_dsl_resolved_arguments() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* block = builder.build_block({Type::Int32, Type::Int32});
  builder.move_to_end(block);
  Value* x = block->arg(0);
  Value* y = block->arg(1);
  Inst* first = builder.build_add(x, y);
  Inst* second = builder.build_sub(x, y);
  Inst* root = builder.build_and(x, first);
  builder.build_exit();
  section.autoname();
  NameMap<Value*> substs(&section);
  substs[first] = second;
  substs[second] = x;
  root->substitute_args_iterated(substs);
  unittest_assert(root->arg(0) == x && root->arg(1) == x);
  unittest_assert(substs[first] == x && substs[second] == x);
  size_t before = builder.next_name();
  unittest_assert(builder.try_simplify(root) == x);
  unittest_assert(builder.next_name() == before);
  substs[(NamedValue*) x] = y;
  root->substitute_args_iterated(substs);
  unittest_assert(builder.try_simplify(root) == y);
  builder.set_next_name();
  builder.move_before(block, root);
  Inst* fresh = builder.build_add(x, y);
  root->set_arg(0, fresh);
  root->set_arg(1, fresh);
  root->substitute_args_iterated(substs);
  unittest_assert(root->arg(0) == fresh);
  unittest_assert(builder.try_simplify(root) == fresh);
}

void test_rule_dsl_local_rewriter() {
  for (bool trace : {false, true}) {
    for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      Builder builder(&section);
      Block* block = builder.build_block({Type::Ptr, type, type, Type::Bool});
      builder.move_to_end(block);
      Value* x = block->arg(1);
      Value* y = block->arg(2);
      Inst* miss = builder.build_add(x, y);
      size_t before = builder.next_name();
      unittest_assert(builder.try_simplify(miss) == nullptr);
      unittest_assert(builder.next_name() == before);
      StoreInst* canceled = builder.build_store(block->arg(0), builder.build_and(x, x), 0, 0);
      Value* sub = builder.build_sub(x, builder.build_const(type, 7));
      Value* nested = builder.build_and(sub, sub);
      StoreInst* rewritten = builder.build_store(block->arg(0), nested, 0, 8);
      Value* shared = builder.build_or(x, y);
      StoreInst* reused = builder.build_store(block->arg(0), builder.build_and(shared, shared), 0, 16);
      Value* zero = builder.build_and(x, builder.build_const(type, 0));
      StoreInst* constant = builder.build_store(block->arg(0), zero, 0, 24);
      StoreInst* forwarded = builder.build_store(block->arg(0), builder.build_and(x, canceled->value()), 0, 40);
      Value* select = builder.build_select(block->arg(3), builder.build_poison(type), x);
      StoreInst* selected = builder.build_store(block->arg(0), select, 0, 32);
      builder.build_exit();
      section.order_blocks(BlockOrdering::Dominator);
      section.autoname();
      KnownBits facts(&section);
      builder.set_next_name();
      builder.move_before(block, miss);
      Value* fresh = builder.build_add(x, y);
      KnownBits::Bits missing = facts.at(fresh);
      unittest_assert(missing.type == type && missing.mask == 0 && missing.value == 0);
      if (trace) {
        Chain chain;
        chain.add(block);
        SimplifyTrace::run(&section, &chain);
      } else {
        Simplify::run(&section, 2);
      }
      unittest_assert(canceled->value() == x);
      AddInst* addition = dynamic_cast<AddInst*>(rewritten->value());
      unittest_assert(addition && addition->arg(0) == x);
      check_const(addition->arg(1), type, uint64_t(-7) & type_mask(type));
      unittest_assert(reused->value() == shared);
      check_const(constant->value(), type, 0);
      unittest_assert(forwarded->value() == x);
      unittest_assert(selected->value() == select);
      unittest_assert(!section.verify(std::cout));
      uint64_t output[6] = {};
      Interpreter interpreter(&section, {Interpreter::Bits::constant(output),
                              Interpreter::Bits::constant(type, type_mask(type)),
                              Interpreter::Bits::constant(type, 5), Interpreter::Bits::constant(false)});
      unittest_assert(interpreter.run() == Interpreter::Event::Exit);
      unittest_assert(output[0] == type_mask(type));
      unittest_assert(output[1] == ((type_mask(type) - 7) & type_mask(type)));
      unittest_assert(output[2] == type_mask(type));
      unittest_assert(output[3] == 0);
      unittest_assert(output[4] == type_mask(type));
      unittest_assert(output[5] == type_mask(type));
    }
  }
}

void test_fold_select_unselected_poison() {
  for (bool true_arm : {false, true}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Ptr, Type::Bool});
    builder.move_to_end(block);
    Value* cond = block->arg(1);
    Value* poison = builder.build_poison(Type::Bool);
    Value* result = true_arm ? builder.fold_select(cond, cond, poison)
                             : builder.fold_select(cond, poison, cond);
    unittest_assert(dynamic_cast<SelectInst*>(result));
    builder.build_store(block->arg(0), result, 0, 0);
    builder.build_exit();
    unittest_assert(!section.verify(std::cout));
    uint8_t output = 42;
    Interpreter interpreter(&section, {Interpreter::Bits::constant(&output), Interpreter::Bits::constant(true_arm)});
    unittest_assert(interpreter.run() == Interpreter::Event::Exit);
    unittest_assert(output == uint8_t(true_arm));
  }
}

void check_one_hot_decoder(Type address_type, Type result_type) {
  unsigned width = type_width(result_type);
  unsigned prefix_width = width / 2 - 1;
  for (bool bounded : {true, false}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Ptr, address_type});
    builder.move_to_end(block);
    Value* addr = block->arg(1);
    if (bounded) {
      addr = builder.build_and(addr, builder.build_const(address_type, width - 1));
    }
    Value* prefix = builder.build_const(result_type, 0);
    for (unsigned i = 1; i < width; i++) {
      Value* match = builder.build_eq(addr, builder.build_const(address_type, i));
      Value* lane = builder.build_resize_u(match, result_type);
      if (i == 1) {
        prefix = lane;
      } else {
        lane = builder.build_shl(lane, builder.build_const(result_type, i - 1));
        prefix = builder.build_or(lane, prefix);
      }
      if (i == prefix_width) {
        builder.build_store(block->arg(0), prefix, 0, 0);
      }
    }
    StoreInst* output = builder.build_store(block->arg(0), prefix, 0, 8);
    builder.build_exit();
    section.order_blocks(BlockOrdering::Dominator);
    Simplify::run(&section, 3);
    unittest_assert(!section.verify(std::cout));
    if (bounded) {
      unittest_assert(dynamic_cast<ShrUInst*>(output->value()));
    }
    for (unsigned sample = 0; sample < 258; sample++) {
      uint64_t raw = sample;
      if (sample >= 256) {
        uint64_t high_bit = uint64_t(1) << (type_width(address_type) - 1);
        raw = sample == 256 ? high_bit | 3 : type_mask(address_type);
      }
      uint64_t results[2] = {};
      Interpreter interpreter(&section, {Interpreter::Bits::constant(results),
                                        Interpreter::Bits::constant(address_type, raw)});
      unittest_assert(interpreter.run() == Interpreter::Event::Exit);
      uint64_t index = bounded ? raw & (width - 1) : raw;
      uint64_t expected = index >= 1 && index < width ? uint64_t(1) << (index - 1) : 0;
      unittest_assert(results[0] == (expected & ((uint64_t(1) << prefix_width) - 1)));
      unittest_assert(results[1] == expected);
    }
  }
}

void test_simplify_one_hot_decoder() {
  for (Type address : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    for (Type result : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
      check_one_hot_decoder(address, result);
    }
  }
}

void test_knownbits_variable_shift_witness() {
  check_simplify_text(R"(section {
b0(%0: Ptr, %5787: Int8):
  %5788 = And %5787, 31:Int8
  %5789 = ResizeU %5788, type=Int64
  %5791 = ResizeX %5789, type=Int32
  %5794 = ShrU 4294967295:Int32, %5791
  %5795 = ResizeX %5794, type=Bool
  Store %0, %5795, flags={}, aliasing=0, offset=0
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int8):
  %2 = And %1, 31:Int8
  %3 = ResizeU %2, type=Int64
  %4 = ResizeU %3, type=Int32
  %5 = ShrU 4294967295:Int32, %4
  Store %0, 1:Bool, flags={}, aliasing=0, offset=0
  Exit
}
)");
}

void test_cse_pure_loads_across_guards() {
  Context context;
  Allocator allocator;
  Section section(context, allocator);
  Builder builder(&section);
  Block* entry = builder.build_block(std::vector<Type>{Type::Ptr, Type::Ptr, Type::Bool});
  Block* body = builder.build_block();
  Block* exit = builder.build_block();
  builder.move_to_end(entry);
  Value* first = builder.build_load(entry->arg(0), Type::Int32, LoadFlags::Pure, 1, 0);
  builder.build_branch(entry->arg(2), body, exit);
  builder.move_to_end(body);
  builder.build_store(entry->arg(1), builder.build_const(Type::Int32, 7), 1, 4);
  builder.build_call(builder.build_symbol(Type::Ptr, "pure_load_call"), Type::Void, std::vector<Value*>{});
  Value* second = builder.build_load(entry->arg(0), Type::Int32, LoadFlags::Pure, 1, 0);
  StoreInst* output = builder.build_store(entry->arg(1), second, 2, 0);
  builder.build_exit();
  builder.move_to_end(exit);
  builder.build_exit();
  OrderBlocks::run(&section, BlockOrdering::Natural);
  CommonSubexprElim::run(&section);
  unittest_assert(output->value() == first);
  unittest_assert(!section.verify(std::cout));
}

void test_fold_clz_constant_select();

void test_simplify_constant_enable_cond_memory() {
  check_pass_text(R"(section {
b0(%0: Ptr, %1: Int32, %2: Bool):
  %3 = CondLoad %0, 1:Bool, type=Int32, flags={}, aliasing=1, offset=0
  %4 = CondLoad %0, 0:Bool, type=Int32, flags={}, aliasing=2, offset=0
  CondStore %0, %3, 1:Bool, flags={}, aliasing=3, offset=0
  CondStore %0, %4, 0:Bool, flags={}, aliasing=4, offset=0
  CondStore %0, %1, %2, flags={}, aliasing=5, offset=0
  Exit
}
)", R"(section {
b0(%0: Ptr, %1: Int32, %2: Bool):
  %3 = Load %0, type=Int32, flags={}, aliasing=1, offset=0
  Store %0, %3, flags={}, aliasing=3, offset=0
  CondStore %0, %1, %2, flags={}, aliasing=5, offset=0
  Exit
}
)", false);
}

void test_simplifycfg_transitive_block_arguments() {
  Context context;
  Allocator allocator;
  std::istringstream input(R"(section {
b0(%0: Ptr, %1: Bool):
  Branch %1, true_block=b1, false_block=b3
b1:
  Branch 0:Bool, true_block=b7, false_block=b2
b2:
  Jump 0:Int64, block=b4
b3:
  Jump 0:Int64, block=b4
b4(%2: Int64):
  Jump %2, block=b5
b5(%3: Int64):
  Branch %1, true_block=b6, false_block=b7
b6:
  Store %0, %3, flags={}, aliasing=0, offset=0
  Jump block=b7
b7:
  Exit
})");
  Section* section = SectionReader<>::read_section(context, allocator, input);
  OrderBlocks::run(section, BlockOrdering::Natural);
  unittest_assert(!section->verify(std::cerr));
  SimplifyCFG::run(section);
  unittest_assert(!section->verify(std::cerr));
  for (uint64_t condition : {0, 1}) {
    uint64_t output = 42;
    Interpreter interpreter(section, {
      Interpreter::Bits::constant(Type::Ptr, (uint64_t) &output),
      Interpreter::Bits::constant(Type::Bool, condition)
    });
    interpreter.run_until(Interpreter::Event::Exit);
    unittest_assert(output == (condition ? 0 : 42));
  }
  delete section;
}

int main(int argc, char** argv) {
  metajit::LLVMCodeGen::initilize_llvm_jit();

  DiffTestSuite suite("tests/output/test_opt", argc, argv);
  suite.test("saturating use counts").run(test_saturating_use_counts);
  suite.test("saturating use counts saturation").run(test_saturating_use_counts_saturation);
  suite.test("saturating use counts loop").run(test_saturating_use_counts_loop);
  suite.test("simplify one hot decoder").run(test_simplify_one_hot_decoder);
  suite.test("simplify skip dead").run(test_simplify_skip_dead);
  suite.test("knownbits variable shift witness").run(test_knownbits_variable_shift_witness);

  suite.test("rule DSL builder integration").run(test_rule_dsl_builder_integration);
  suite.test("rule DSL local rewriter").run(test_rule_dsl_local_rewriter);
  suite.test("rule DSL resolved arguments").run(test_rule_dsl_resolved_arguments);
  suite.test("rule DSL redundant constants").run(test_rule_dsl_redundant_constants);
  suite.test("rule DSL single use").run(test_rule_dsl_single_use);
  suite.test("rule DSL single use trace").run(test_rule_dsl_single_use_trace);
  suite.test("rule DSL known bits").run(test_rule_dsl_known_bits);
  suite.test("rule DSL known select").run(test_rule_dsl_known_select);
  suite.test("rule DSL known resize roundtrip").run(test_rule_dsl_known_resize_roundtrip);
  suite.test("fold constant select propagation").run(test_fold_constant_select_propagation);
  suite.test("fold rotate patterns").run(test_fold_rotate_patterns);
  suite.test("fold shift zero value").run(test_fold_shift_zero_value);
  suite.test("fold select equal arms").run(test_fold_select_equal_arms);
  suite.test("fold non integer select equality").run(test_fold_non_integer_select_equality);
  suite.test("fold mod u power of two").run(test_fold_mod_u_power_of_two);
  suite.test("fold select unselected poison").run(test_fold_select_unselected_poison);

  suite.test("cse commutative operands").run(test_cse_commutative_operands);
  suite.test("cse ordered operands").run(test_cse_ordered_operands);
  suite.test("cse commutative after substitution").run(test_cse_commutative_after_substitution);
  suite.test("cse constant hash mixes type and value separately").run([]() {
    Const first(Type::Int8, 3);
    Const same(Type::Int8, 3);
    Const second(Type::Int16, 2);
    unittest_assert(first.equals(&same));
    unittest_assert(first.hash() == same.hash());
    unittest_assert(!first.equals(&second));
    unittest_assert(first.hash() != second.hash());
  });
  suite.test("cse load hash mixes aliasing and offset separately").run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Ptr});
    builder.move_to_end(block);
    Value* ptr = block->arg(0);
    LoadInst* first = builder.build_load(ptr, Type::Bool, LoadFlags::InBounds, -356, 1314);
    LoadInst* second = builder.build_load(ptr, Type::Bool, LoadFlags::InBounds, -370, 1328);
    unittest_assert(!first->equals(second));
    unittest_assert(first->hash() != second->hash());
  });
  suite.test("cse store load forwarding").run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    builder.move_to_end(builder.build_block({Type::Ptr, Type::Int32}));
    builder.build_store(builder.entry_arg(0), builder.entry_arg(1), 1, 8);
    Value* load = builder.build_load(builder.entry_arg(0), Type::Int32, {}, 1, 8);
    StoreInst* output = builder.build_store(builder.entry_arg(0), load, 1, 0);
    builder.build_exit();
    section.order_blocks(BlockOrdering::Dominator);
    CommonSubexprElim::run(&section);
    unittest_assert(output->value() == builder.entry_arg(1));
  });
  suite.test("cse pure loads across guards and calls").run(test_cse_pure_loads_across_guards);
  suite.test("fold xor same operand").run(test_fold_xor_same_operand);
  suite.test("fold lt_u same operand").run(test_fold_lt_u_same_operand);
  suite.test("fold lt_s same operand").run(test_fold_lt_s_same_operand);
  suite.test("fold and repeated operand").run(test_fold_and_repeated_operand);
  suite.test("fold or negated or operand").run(test_fold_or_negated_or_operand);
  suite.test("fold or xor operand").run(test_fold_or_xor_operand);
  suite.test("fold or repeated operand").run(test_fold_or_repeated_operand);
  suite.test("fold unmasked shift pairs").run(test_fold_unmasked_shift_pairs);
  suite.test("fold shift pairs int64 boundaries").run(test_fold_shift_pairs_int64_boundaries);
  suite.test("fold shr u shl equal").run(test_fold_shr_u_shl_equal);
  suite.test("fold resize or shl").run(test_fold_resize_or_shl);
  suite.test("fold resize add even bool").run(test_fold_resize_add_even_bool);
  suite.test("simplify shr u shl equal").run(test_simplify_shr_u_shl_equal);
  suite.test("simplify shr u shl known no loss right").run(test_simplify_shr_u_shl_known_no_loss_right);
  suite.test("builder is always equal").run(test_builder_is_always_equal);
  suite.test("fold equal constants factoring").run(test_fold_equal_constants_factoring);
  suite.test("fold equal constants absorption").run(test_fold_equal_constants_absorption);
  suite.test("fold equal constants complement absorption").run(test_fold_equal_constants_complement_absorption);
  suite.test("fold equal constants repeated_or").run(test_fold_equal_constants_repeated_or);
  suite.test("fold equal constants xor_or").run(test_fold_equal_constants_xor_or);
  suite.test("fold equal constants negated_or").run(test_fold_equal_constants_negated_or);
  suite.test("fold equal constants select").run(test_fold_equal_constants_select);
  suite.test("fold or factoring").run(test_fold_or_factoring);
  suite.test("fold and factoring").run(test_fold_and_factoring);
  suite.test("fold and mixed absorption").run(test_fold_and_mixed_absorption);
  suite.test("fold or mixed absorption").run(test_fold_or_mixed_absorption);
  suite.test("fold or absorption").run(test_fold_or_absorption);
  suite.test("fold or complement absorption").run(test_fold_or_complement_absorption);
  suite.test("fold and complement absorption").run(test_fold_and_complement_absorption);
  suite.test("fold and xor constant").run(test_fold_and_xor_constant);
  suite.test("fold and xor subset").run(test_fold_and_xor_subset);
  suite.test("fold and absorption").run(test_fold_and_absorption);
  suite.test("fold unspecified extension roundtrip").run(test_fold_unspecified_extension_roundtrip);
  suite.test("fold narrowing resize uu").run(test_fold_narrowing_resize_uu);
  suite.test("fold narrowing resize ux").run(test_fold_narrowing_resize_ux);
  suite.test("fold narrowing resize xu").run(test_fold_narrowing_resize_xu);
  suite.test("fold nested unsigned resizes").run(test_fold_nested_unsigned_resizes);
  suite.test("fold unsigned extension roundtrip").run(test_fold_unsigned_extension_roundtrip);
  suite.test("fold nested narrowing resize x").run(test_fold_nested_narrowing_resize_x);
  suite.test("fold resize x sign bit").run(test_fold_resize_x_sign_bit);
  suite.test("fold resize x sign bit negative").run(test_fold_resize_x_sign_bit_negative);
  suite.test("fold masked resize roundtrip").run(test_fold_masked_resize_roundtrip);
  suite.test("fold masked resize without roundtrip").run(test_fold_masked_resize_without_roundtrip);
  suite.test("fold add complement to sub").run(test_fold_add_complement_to_sub);
  suite.test("fold sub eq zero").run(test_fold_sub_eq_zero);
  suite.test("fold mul power of two").run(test_fold_mul_power_of_two);
  suite.test("fold mul power of two negative").run(test_fold_mul_power_of_two_negative);
  suite.test("fold sub same operand").run(test_fold_sub_same_operand);
  suite.test("simplify overwritten bytes").run(test_simplify_overwritten_bytes);
  suite.test("simplify used bits other use").run(test_simplify_used_bits_other_use);
  suite.test("used bits missing values").run(test_used_bits_missing_values);
  suite.test("simplify used bits recompute").run(test_simplify_used_bits_recompute);
  suite.test("simplify used bits xor or constants").run(test_simplify_used_bits_xor_or_constants);
  suite.test("simplify used bits add constant").run(test_simplify_used_bits_add_constant);
  suite.test("simplify used bits effects").run(test_simplify_used_bits_effects);
  suite.test("simplify used bits shl mask").run(test_simplify_used_bits_shl_mask);
  suite.test("narrowing resize normalization").run(test_narrowing_resize_normalization);
  suite.test("simplify widening resize used bits").run(test_simplify_widening_resize_used_bits);
  suite.test("simplify used bits load address").run(test_simplify_used_bits_load_address);
  suite.diff_test("simplify overwritten bytes differential").run(test_simplify_overwritten_bytes_differential);

  suite.test("freeze_preserves_output_relationship").run([]() {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* entry = builder.build_block({Type::Ptr});
    builder.move_to_end(entry);
    Value* a = builder.build_and(builder.build_poison(Type::Int8), builder.build_const(Type::Int8, 1));
    Value* frozen = builder.build_freeze(a);
    AndInst* masked = builder.build_and(frozen, builder.build_const(Type::Int8, 2));
    StoreInst* frozen_store = builder.build_store(entry->arg(0), frozen, AliasingGroup(0), 0);
    StoreInst* masked_store = builder.build_store(entry->arg(0), masked, AliasingGroup(0), 1);
    builder.build_exit();
    section.order_blocks(BlockOrdering::Dominator);
    unittest_assert(!section.verify(std::cout));
    Simplify::run(&section, 4);
    unittest_assert(!section.verify(std::cout));
    unittest_assert(frozen_store->value() == frozen);
    unittest_assert(masked_store->value() == masked);
    unittest_assert(masked->arg(0) == frozen);
  });

  suite.test("natural block order deep chain").run(test_natural_order_deep_chain);

  suite.diff_test("resize_resize_to_mask").run([](Builder& builder, TestData& data) {

    Value* input = data.input(Type::Int64);
    Value* smaller = builder.fold_resize_x(input, Type::Int8);
    Value* wide = builder.fold_resize_u(smaller, Type::Int64);
    data.output(wide);

    // it's really the smart constructors that do this.
    // the ResizeX would be removed by DeadCodeElim
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = ResizeU %1, type=Int8
  %3 = And %1, 255:Int64
  Store %0, %3, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });

  suite.diff_test("shru_and_shl_to_and").run([](Builder& builder, TestData& data) {

    Value* input = data.input(Type::Int64);
    Value* shifted = builder.fold_shr_u(input, builder.build_const(Type::Int64, 1));
    Value* anded = builder.fold_and(shifted, builder.build_const(Type::Int64, 3));
    Value* back = builder.fold_shl(anded, builder.build_const(Type::Int64, 1));
    data.output(back);

    // it's really the smart constructors that do this.
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = ShrU %1, 1:Int64
  %3 = And %2, 3:Int64
  %4 = And %1, 6:Int64
  Store %0, %4, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });

  suite.diff_test("shru_and_shl_to_shr").run([](Builder& builder, TestData& data) {

    Value* input = data.input(Type::Int64);
    Value* shifted = builder.fold_shr_u(input, builder.build_const(Type::Int64, 10));
    Value* anded = builder.fold_and(shifted, builder.build_const(Type::Int64, 1));
    Value* back = builder.fold_shl(anded, builder.build_const(Type::Int64, 1));
    data.output(back);

    // it's really the smart constructors that do this.
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = ShrU %1, 10:Int64
  %3 = And %2, 1:Int64
  %4 = ShrU %1, 9:Int64
  %5 = And %4, 2:Int64
  Store %0, %5, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });

  suite.diff_test("shru_and_shl_to_shl").run([](Builder& builder, TestData& data) {

    Value* input = data.input(Type::Int64);
    Value* shifted = builder.fold_shr_u(input, builder.build_const(Type::Int64, 1));
    Value* anded = builder.fold_and(shifted, builder.build_const(Type::Int64, 1));
    Value* back = builder.fold_shl(anded, builder.build_const(Type::Int64, 3));
    data.output(back);

    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = ShrU %1, 1:Int64
  %3 = And %2, 1:Int64
  %4 = Shl %1, 2:Int64
  %5 = And %4, 8:Int64
  Store %0, %5, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });


  suite.diff_test("shl_and_shl_to_shl").run([](Builder& builder, TestData& data) {

    Value* input = data.input(Type::Int64);
    Value* shifted = builder.fold_shl(input, builder.build_const(Type::Int64, 1));
    Value* anded = builder.fold_and(shifted, builder.build_const(Type::Int64, 0xff));
    Value* back = builder.fold_shl(anded, builder.build_const(Type::Int64, 3));
    data.output(back);

    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = Shl %1, 1:Int64
  %3 = And %2, 255:Int64
  %4 = Shl %1, 4:Int64
  %5 = And %4, 2040:Int64
  Store %0, %5, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });

  suite.diff_test("or_and_and_to_or").run([](Builder& builder, TestData& data) {
    Value* input = data.input(Type::Int64);
    Value* part1 = builder.fold_and(input, builder.build_const(Type::Int64, 3));
    Value* part2 = builder.fold_and(input, builder.build_const(Type::Int64, 12));
    Value* result = builder.fold_or(part1, part2);
    data.output(result);

    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = And %1, 3:Int64
  %3 = And %1, 12:Int64
  %4 = And %1, 15:Int64
  Store %0, %4, flags={}, aliasing=0, offset=8
}
)", builder.section());
  });

  suite.diff_test("and_or_and_shortcut").run([](Builder& builder, TestData& data) {
    Value* input1 = data.input(Type::Int64);
    Value* input2 = data.input(Type::Int64);
    Value* part1 = builder.fold_and(input1, builder.build_const(Type::Int64, 0xff00));
    Value* part2 = builder.fold_or(input2, part1);
    Value* result = builder.fold_and(part2, builder.build_const(Type::Int64, 0xffff00ff));
    data.output(result);

    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  %3 = And %1, 65280:Int64
  %4 = Or %2, %3
  %5 = And %2, 4294902015:Int64
  Store %0, %5, flags={}, aliasing=0, offset=16
}
)", builder.section());
  });

  for (bool nested_true : {false, true}) {
    suite.diff_test(nested_true ? "fold_select_nested_true" : "fold_select_nested_false").run([nested_true](Builder& builder, TestData& data) {
      Value* cond = data.input(Type::Bool);
      Value* zero = builder.build_const(Type::Int8, 0);
      Value* one = builder.build_const(Type::Int8, 1);
      Value* two = builder.build_const(Type::Int8, 2);
      Value* four = builder.build_const(Type::Int8, 4);
      Value* inner = nested_true
        ? builder.build_select(cond, four, one)
        : builder.build_select(cond, one, four);
      Value* middle = nested_true
        ? builder.build_select(cond, inner, two)
        : builder.build_select(cond, two, inner);
      Value* result = nested_true
        ? builder.fold_select(cond, middle, zero)
        : builder.fold_select(cond, zero, middle);
      auto* select = dynamic_cast<SelectInst*>(result);
      unittest_assert(select);
      unittest_assert(select->cond() == cond);
      unittest_assert(select->arg(1) == (nested_true ? four : zero));
      unittest_assert(select->arg(2) == (nested_true ? zero : four));
      data.output(result);
    });
  }

  suite.diff_test("select_and_knownbits").run([](Builder& builder, TestData& data) {

    Value* cond = data.input(Type::Bool);
    Value* value = data.input(Type::Int64);

    // knownbits optimizes this condition to false
    Value* select_cond = builder.build_and(
      builder.build_resize_u(cond, Type::Int64),
      builder.build_const(Type::Int64, 2)
    );
    Value* select = builder.build_select(builder.build_resize_u(select_cond, Type::Bool), builder.build_const(Type::Int64, 0), value);
    data.output(select);

    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  %3 = ResizeU %1, type=Int64
  Store %0, %2, flags={}, aliasing=0, offset=16
}
)", builder.section());
  });

  suite.diff_test("and_idempotent_not_constant").run([](Builder& builder, TestData& data) {
    Value* in1 = data.input(Type::Int8);
    Value* in2 = data.input(Type::Int8);
    Value* x = builder.build_and(in1, builder.build_const(Type::Int8, 0b11110000));
    // (x = ____0000) & (y = 1111____) -> x
    Value* y = builder.build_or(in2, builder.build_const(Type::Int8, 0b11110000));
    data.output(builder.build_and(x, y));
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int8, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int8, flags={}, aliasing=0, offset=1
  %3 = And %1, 240:Int8
  %4 = Or %2, 240:Int8
  Store %0, %3, flags={}, aliasing=0, offset=2
}
)", builder.section());
  });

  suite.diff_test("fold_and_nested_constants").run([](Builder& builder, TestData& data) {
    Value* input = data.input(Type::Int8);
    Value* inner = builder.build_and(input, builder.build_const(Type::Int8, 0xf0));
    for (uint64_t mask : {0x3c, 0x0f}) {
      Value* constant = builder.build_const(Type::Int8, mask);
      for (bool swapped : {false, true}) {
        Value* result = swapped
          ? builder.fold_and(constant, inner)
          : builder.fold_and(inner, constant);
        if (mask == 0x0f) {
          auto* zero = dynamic_cast<Const*>(result);
          unittest_assert(zero && zero->value() == 0);
        } else {
          auto* and_inst = dynamic_cast<AndInst*>(result);
          unittest_assert(and_inst && and_inst->arg(0) == input);
          auto* folded_mask = dynamic_cast<Const*>(and_inst->arg(1));
          unittest_assert(folded_mask && folded_mask->value() == 0x30);
        }
        data.output(result);
      }
    }
  });

  suite.diff_test("or_idempotent").run([](Builder& builder, TestData& data) {
    Value* value = data.input(Type::Int16);
    Value* value2 = builder.build_or(value, builder.build_const(Type::Int16, 0b11));
    // the second or is unnecessary
    Value* value3 = builder.build_or(value2, builder.build_const(Type::Int16, 0b11));
    data.output(value3);
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int16, flags={}, aliasing=0, offset=0
  %2 = Or %1, 3:Int16
  Store %0, %2, flags={}, aliasing=0, offset=2
}
)", builder.section());
  });

  suite.diff_test("or_and_one_component").run([](Builder& builder, TestData& data) {
    Value* value1 = data.input(Type::Int16);
    Value* value2 = data.input(Type::Int16);
    Value* value3 = data.input(Type::Int16);
    Value* masked = builder.fold_and(value3, builder.build_const(Type::Int16, 0xf000));
    Value* shifted = builder.fold_shl(value2, builder.build_const(Type::Int16, 14));
    Value* orop1 = builder.fold_or(masked, value1);
    Value* orop2 = builder.fold_or(orop1, shifted);
    data.output(builder.fold_and(orop2, builder.build_const(Type::Int16, 0xfff)));
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int16, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int16, flags={}, aliasing=0, offset=2
  %3 = Load %0, type=Int16, flags={}, aliasing=0, offset=4
  %4 = And %3, 61440:Int16
  %5 = Shl %2, 14:Int16
  %6 = Or %4, %1
  %7 = Or %6, %5
  %8 = And %1, 4095:Int16
  Store %0, %8, flags={}, aliasing=0, offset=6
}
)", builder.section());
  });

  suite.diff_test("or_usedbits").run([](Builder& builder, TestData& data) {
    Value* value1 = data.input(Type::Int16);
    Value* value2 = builder.build_resize_s(value1, Type::Int32);
    Value* value3 = builder.build_or(value2, builder.build_const(Type::Int32, 0xffff0000));
    data.output(value3);
    check_simplify(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int16, flags={}, aliasing=0, offset=0
  %2 = ResizeX %1, type=Int32
  %3 = Or %2, 4294901760:Int32
  Store %0, %3, flags={}, aliasing=0, offset=4
}
)", builder.section());
  });

  suite.diff_test("simplify removes idempotent And Or ops").run(test_and_or_idempotence_simplify);

  // tests for SimplifyCFG
  suite.test("simplifycfg preserves externally used block arguments").run([]() {
    Context context;
    Allocator allocator;
    std::istringstream input(R"(section {
b0(%0: Ptr, %1: Bool):
    Branch %1, true_block=b1, false_block=b2
b1:
    Jump 1:Int64, block=b3
b2:
    Jump 0:Int64, block=b3
b3(%2: Int64):
    Jump block=b4
b4:
    Branch 0:Bool, true_block=b4, false_block=b5
b5:
    Store %0, %2, flags={}, aliasing=0, offset=0
    Exit
})");
    Section* section = SectionReader<>::read_section(context, allocator, input);
    section->set_ordering(BlockOrdering::Natural);
    unittest_assert(!section->verify(std::cerr));
    SimplifyCFG::run(section);
    unittest_assert(!section->verify(std::cerr));
    for (size_t input = 0; input < 2; input++) {
      uint64_t output = 0;
      Interpreter interpreter(section, {
        Interpreter::Bits::constant(Type::Ptr, (uint64_t) &output),
        Interpreter::Bits::constant(Type::Bool, input)
      });
      interpreter.run_until(Interpreter::Event::Exit);
      unittest_assert(output == input);
    }
    delete section;
  });

  suite.diff_test("simplifycfg unreachable blocks").run([](Builder& builder, TestData& data) {
    Block* unreachable1 = builder.build_block();
    Block* unreachable2 = builder.build_block();

    data.output(builder.build_const(Type::Int64, 42));
    builder.build_exit();

    builder.move_to_end(unreachable1);
    builder.build_jump(unreachable2);
    builder.move_to_end(unreachable2);
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  Store %0, 42:Int64, flags={}, aliasing=0, offset=0
  Exit
}
)", builder.section());
  });
  suite.diff_test("simplifycfg branch with const true").run([](Builder& builder, TestData& data) {
    Value* cond = builder.build_const(Type::Bool, 1);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block();

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);
    data.output(builder.build_const(Type::Int64, 42));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  Store %0, 42:Int64, flags={}, aliasing=0, offset=0
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch with both targets same").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);
    Block* then_block = builder.build_block();

    builder.build_branch(cond, then_block, then_block);
    builder.move_to_end(then_block);
    data.output(builder.build_const(Type::Int64, 42));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  Store %0, 42:Int64, flags={}, aliasing=0, offset=8
  Exit
}
)", builder.section());
    });

    suite.diff_test("simplifycfg jump-threading with args").run([](Builder& builder, TestData& data) {
    Value* cond1 = data.input(Type::Bool);
    Value* cond2 = data.input(Type::Bool);

    Block* b1 = builder.build_block();
    Block* b1_false = builder.build_block();
    Block* b1_true = builder.build_block();
    Block* b1_false_local = builder.build_block();
    Block* b2 = builder.build_block();
    Block* pass_through = builder.build_block({Type::Int64});
    Block* final_target = builder.build_block({Type::Int64});

    builder.build_branch(cond1, b1, b1_false);

    builder.move_to_end(b1_false);
    builder.build_jump(final_target, {builder.build_const(Type::Int64, 3)});

    builder.move_to_end(b1);
    builder.build_branch(cond2, b1_true, b1_false_local);

    builder.move_to_end(b1_true);
    builder.build_jump(b2);

    builder.move_to_end(b1_false_local);
    builder.build_jump(pass_through, {builder.build_const(Type::Int64, 1)});

    builder.move_to_end(b2);
    builder.build_jump(pass_through, {builder.build_const(Type::Int64, 2)});

    builder.move_to_end(pass_through);
    builder.build_jump(final_target, {pass_through->arg(0)});

    builder.move_to_end(final_target);
    data.output(final_target->arg(0));
    builder.build_exit();

    // pass_through should be bypassed.
    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Bool, flags={}, aliasing=0, offset=1
  Branch %1, true_block=b1, false_block=b4
b1:
  Branch %2, true_block=b2, false_block=b3
b2:
  Jump 2:Int64, block=b5
b3:
  Jump 1:Int64, block=b5
b4:
  Jump 3:Int64, block=b5
b5(%8: Int64):
  Store %0, %8, flags={}, aliasing=0, offset=8
  Exit
}
)", builder.section());
    });

    suite.diff_test("simplifycfg jump with args further substs").run([](Builder& builder, TestData& data) {
    Value* cond = builder.build_const(Type::Bool, 0);
    Value* input = data.input(Type::Int64);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {builder.build_const(Type::Int64, 42)});
    builder.move_to_end(else_block);
    builder.build_jump(merge_block, {input});
    builder.move_to_end(merge_block);
    data.output(merge_block->arg(0));
    builder.build_exit();
    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  Store %0, %1, flags={}, aliasing=0, offset=8
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg invalidates dominator order").run([](Builder& builder, TestData& data) {
    Value* cond1 = data.input(Type::Bool);
    Value* input = data.input(Type::Int64);
    Block* branch_block = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});
    Block* return_block = builder.build_block();
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();

    builder.build_branch(cond1, branch_block, then_block);

    builder.move_to_end(branch_block);
    Value* cond = builder.build_const(Type::Bool, 1);
    builder.build_branch(cond, then_block, else_block);

    builder.move_to_end(merge_block);
    builder.build_jump(return_block);
    builder.move_to_end(return_block);
    data.output(merge_block->arg(0));
    builder.build_exit();
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {builder.build_const(Type::Int64, 42)});
    builder.move_to_end(else_block);
    builder.build_jump(merge_block, {input});
    builder.section()->set_ordering(BlockOrdering::Dominator);
    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  Store %0, 42:Int64, flags={}, aliasing=0, offset=16
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg missing substs").run([](Builder& builder, TestData& data) {
    Value* cond1 = data.input(Type::Bool);
    Value* input = data.input(Type::Int64);
    Block* branch_block = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});
    Block* return_block = builder.build_block();
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* then_block2 = builder.build_block();
    Block* else_block2 = builder.build_block();

    builder.build_branch(cond1, branch_block, then_block);

    builder.move_to_end(branch_block);
    Value* cond = builder.build_const(Type::Bool, 1);
    builder.build_branch(cond, then_block, else_block);

    builder.move_to_end(merge_block);
    Value* cond2 = data.input(Type::Bool);
    builder.build_branch(cond2, then_block2, else_block2);
    builder.move_to_end(then_block2);
    data.output(data.input(Type::Bool));
    data.output(cond2);
    builder.build_jump(return_block);
    builder.move_to_end(else_block2);
    data.output(cond2);
    builder.build_jump(return_block);
    builder.move_to_end(return_block);
    data.output(merge_block->arg(0));
    builder.build_exit();
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {builder.build_const(Type::Int64, 42)});
    builder.move_to_end(else_block);
    builder.build_jump(merge_block, {input});
    builder.section()->set_ordering(BlockOrdering::Dominator);
    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  %3 = Load %0, type=Bool, flags={}, aliasing=0, offset=16
  Branch %3, true_block=b1, false_block=b2
b1:
  %5 = Load %0, type=Bool, flags={}, aliasing=0, offset=17
  Store %0, %5, flags={}, aliasing=0, offset=18
  Store %0, 1:Bool, flags={}, aliasing=0, offset=19
  Jump block=b3
b2:
  Store %0, 0:Bool, flags={}, aliasing=0, offset=20
  Jump block=b3
b3:
  Store %0, 42:Int64, flags={}, aliasing=0, offset=24
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg jump with args further substs").run([](Builder& builder, TestData& data) {
    Value* input = data.input(Type::Int64);
    Block* arg_block = builder.build_block({Type::Int64});
    builder.build_jump(arg_block, {input});
    builder.move_to_end(arg_block);
    data.output(arg_block->arg(0));
    // now branch and use the arg after the branch
    Value* cond = data.input(Type::Bool);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block();
    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    data.output(arg_block->arg(0));
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    data.output(arg_block->arg(0));
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);
    data.output(arg_block->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  Store %0, %1, flags={}, aliasing=0, offset=8
  %3 = Load %0, type=Bool, flags={}, aliasing=0, offset=16
  Branch %3, true_block=b1, false_block=b2
b1:
  Store %0, %1, flags={}, aliasing=0, offset=24
  Jump block=b3
b2:
  Store %0, %1, flags={}, aliasing=0, offset=32
  Jump block=b3
b3:
  Store %0, %1, flags={}, aliasing=0, offset=40
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch on same bool").run([](Builder& builder, TestData& data) {
    Value* cond1 = data.input(Type::Bool);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block();
    Block* then_then_block = builder.build_block();
    Block* then_else_block = builder.build_block();

    builder.build_branch(cond1, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_branch(cond1, then_then_block, then_else_block);
    builder.move_to_end(then_then_block);
    data.output(builder.build_const(Type::Int64, 1));
    builder.build_jump(merge_block);
    builder.move_to_end(then_else_block);
    data.output(builder.build_const(Type::Int64, 2));
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);
    data.output(builder.build_const(Type::Int64, 42));
    builder.build_exit();
    builder.section()->set_ordering(BlockOrdering::Dominator);

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  Branch %1, true_block=b1, false_block=b2
b1:
  Store %0, 1:Int64, flags={}, aliasing=0, offset=8
  Jump block=b2
b2:
  Store %0, 42:Int64, flags={}, aliasing=0, offset=24
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg recursive substs").run([](Builder& builder, TestData& data) {
    Value* input = data.input(Type::Int64);
    Block* arg_block = builder.build_block({Type::Int64});
    builder.build_jump(arg_block, {input});
    builder.move_to_end(arg_block);
    data.output(arg_block->arg(0));
    // now branch and use the arg after the branch
    Value* cond = data.input(Type::Bool);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block();
    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    data.output(arg_block->arg(0));
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    data.output(arg_block->arg(0));
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);

    // do the same thing again
    Block* arg_block1 = builder.build_block({Type::Int64});
    builder.build_jump(arg_block1, {arg_block->arg(0)});
    builder.move_to_end(arg_block1);
    data.output(arg_block1->arg(0));
    Value* cond1 = data.input(Type::Bool);
    Block* then_block1 = builder.build_block();
    Block* else_block1 = builder.build_block();
    Block* merge_block1 = builder.build_block();
    builder.build_branch(cond1, then_block1, else_block1);
    builder.move_to_end(then_block1);
    data.output(arg_block1->arg(0));
    builder.build_jump(merge_block1);
    builder.move_to_end(else_block1);
    data.output(arg_block1->arg(0));
    builder.build_jump(merge_block1);
    builder.move_to_end(merge_block1);
    data.output(arg_block1->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  Store %0, %1, flags={}, aliasing=0, offset=8
  %3 = Load %0, type=Bool, flags={}, aliasing=0, offset=16
  Branch %3, true_block=b1, false_block=b2
b1:
  Store %0, %1, flags={}, aliasing=0, offset=24
  Jump block=b3
b2:
  Store %0, %1, flags={}, aliasing=0, offset=32
  Jump block=b3
b3:
  Store %0, %1, flags={}, aliasing=0, offset=40
  %10 = Load %0, type=Bool, flags={}, aliasing=0, offset=48
  Branch %10, true_block=b4, false_block=b5
b4:
  Store %0, %1, flags={}, aliasing=0, offset=56
  Jump block=b6
b5:
  Store %0, %1, flags={}, aliasing=0, offset=64
  Jump block=b6
b6:
  Store %0, %1, flags={}, aliasing=0, offset=72
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch jump thread").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block();

    // useless branch
    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);
    data.output(cond);
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  Store %0, %1, flags={}, aliasing=0, offset=1
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch jump thread with args").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);
    Value* val = data.input(Type::Int64);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {val});
    builder.move_to_end(else_block);
    builder.build_jump(merge_block, {val});
    builder.move_to_end(merge_block);
    data.output(merge_block->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  Store %0, %2, flags={}, aliasing=0, offset=16
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch jump thread with const args").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {builder.build_const(Type::Int64, 1)});
    builder.move_to_end(else_block);
    builder.build_jump(merge_block, {builder.build_const(Type::Int64, 1)});
    builder.move_to_end(merge_block);
    data.output(merge_block->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  Store %0, 1:Int64, flags={}, aliasing=0, offset=8
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg branch jump thread with args repeat").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);
    Value* cond2 = data.input(Type::Bool);
    Value* val = data.input(Type::Int64);
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();
    Block* then_block2 = builder.build_block();
    Block* else_block2 = builder.build_block();
    Block* merge_block = builder.build_block({Type::Int64});

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block, {val});
    builder.move_to_end(else_block);
    builder.build_branch(cond2, then_block2, else_block2);
    builder.move_to_end(then_block2);
    builder.build_jump(merge_block, {val});
    builder.move_to_end(else_block2);
    builder.build_jump(merge_block, {val});
    builder.move_to_end(merge_block);
    data.output(merge_block->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Bool, flags={}, aliasing=0, offset=1
  %3 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  Store %0, %3, flags={}, aliasing=0, offset=16
  Exit
}
)", builder.section());
  });

  suite.diff_test("simplifycfg jump thread enables block merge").run([](Builder& builder, TestData& data) {
    // entry branches to thread_me or direct. both jump to target({val}).
    // thread_me is a pure passthrough (single jump), so entry gets threaded
    // through it to target directly. After threading, thread_me loses its only
    // predecessor and is removed, leaving target with a single incoming edge
    // from direct. This requires rescheduling.
    Value* cond = data.input(Type::Bool);
    Value* val = data.input(Type::Int64);
    Block* thread_me = builder.build_block();
    Block* direct = builder.build_block();
    Block* target = builder.build_block({Type::Int64});

    builder.build_branch(cond, thread_me, direct);
    builder.move_to_end(thread_me);
    builder.build_jump(target, {val});
    builder.move_to_end(direct);
    builder.build_jump(target, {val});
    builder.move_to_end(target);
    data.output(target->arg(0));
    builder.build_exit();

    check_simplifycfg(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  %2 = Load %0, type=Int64, flags={}, aliasing=0, offset=8
  Store %0, %2, flags={}, aliasing=0, offset=16
  Exit
}
)", builder.section());
  });

  suite.test("simplifycfg jump thread cycle").run([]() {
    Context context;
    Allocator allocator;
    std::istringstream input(R"(section {
b0(%0: Bool):
    Branch %0, true_block=b1, false_block=b3
b1:
    Jump block=b2
b2:
    Jump block=b1
b3:
    Exit
})");
    Section* section = SectionReader<>::read_section(context, allocator, input);
    section->set_ordering(BlockOrdering::Natural);
    check_simplifycfg(R"(section {
b0(%0: Bool):
  Branch %0, true_block=b1, false_block=b2
b1:
  Jump block=b1
b2:
  Exit
}
)", section);
    delete section;
  });

  suite.test("simplifycfg removes current block").run([]() {
    Context context;
    Allocator allocator;
    std::istringstream input(R"(section {
b0(%0: Ptr):
    Branch 0:Bool, true_block=b1, false_block=b3
b1:
    Store %0, 1:Int32, flags={}, aliasing=0, offset=0
    Branch 0:Bool, true_block=b2, false_block=b3
b2:
    Store %0, 2:Int32, flags={}, aliasing=0, offset=0
    Jump block=b1
b3:
    Store %0, 3:Int32, flags={}, aliasing=0, offset=0
    Exit
})");
    Section* section = SectionReader<>::read_section(context, allocator, input);
    section->set_ordering(BlockOrdering::Dominator);
    check_simplifycfg(R"(section {
b0(%0: Ptr):
  Jump block=b1
b1:
  Store %0, 3:Int32, flags={}, aliasing=0, offset=0
  Exit
}
)", section);
    delete section;
  });

  suite.test("simplifycfg unreachable loop argument").run([]() {
    Context context;
    Allocator allocator;
    std::istringstream input(R"(section {
b0(%0: Ptr, %1: Bool):
    Branch 0:Bool, true_block=b1, false_block=b4
b1:
    Jump 0:Bool, block=b2
b2(%2: Bool):
    Store %0, %2, flags={}, aliasing=0, offset=0
    Branch %1, true_block=b3, false_block=b4
b3:
    Jump %2, block=b2
b4:
    Exit
})");
    Section* section = SectionReader<>::read_section(context, allocator, input);
    section->set_ordering(BlockOrdering::Dominator);
    check_simplifycfg(R"(section {
b0(%0: Ptr, %1: Bool):
  Jump block=b1
b1:
  Exit
}
)", section);
    delete section;
  });

  suite.test("simplifycfg remove duplicate edges").run([]() {
    Context context;
    Allocator allocator;
    std::istringstream input(R"(section {
b0(%0: Bool):
    Branch 0:Bool, true_block=b1, false_block=b3
b1:
    Branch %0, true_block=b2, false_block=b2
b2:
    Exit
b3:
    Exit
})");
    Section* section = SectionReader<>::read_section(context, allocator, input);
    section->set_ordering(BlockOrdering::Natural);
    check_simplifycfg(R"(section {
b0(%0: Bool):
  Exit
}
)", section);
    delete section;
  });

  suite.test("block order loop").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    builder.move_to_end(builder.build_block({Type::Ptr}));
    // build exit block first to make it not natural order
    Block* after_block = builder.build_block();

    Block* loop_block = builder.build_block({Type::Int32, Type::Int32});
    Block* next_block = builder.build_block();

    builder.build_jump(loop_block, {builder.build_const(Type::Int32, 0), builder.build_const(Type::Int32, 0)});
    builder.move_to_end(loop_block);

    Value* counter = loop_block->arg(0);
    Value* sum = loop_block->arg(1);

    builder.build_branch(
      builder.build_lt_u(counter, builder.build_const(Type::Int32, 10)),
      next_block,
      after_block
    );

    builder.move_to_end(next_block);
    builder.build_jump(loop_block, {
      builder.build_add(counter, builder.build_const(Type::Int32, 1)),
      builder.build_add(sum, builder.build_const(Type::Int32, 1))
    });

    builder.move_to_end(after_block);
    builder.build_store(builder.entry_arg(0), sum, AliasingGroup(0), 0);
    builder.build_exit();
    builder.section()->set_ordering(BlockOrdering::None);
    check_block_order(R"(section {
b0(%0: Ptr):
  Jump 0:Int32, 0:Int32, block=b1
b1(%2: Int32, %3: Int32):
  %4 = LtU %2, 10:Int32
  Branch %4, true_block=b2, false_block=b3
b2:
  %6 = Add %2, 1:Int32
  %7 = Add %3, 1:Int32
  Jump %6, %7, block=b1
b3:
  Store %0, %3, flags={}, aliasing=0, offset=0
  Exit
}
)", section);
    assert(section->ordering() == BlockOrdering::Natural);
    // check that verify catches loops if BlockOrdering is Topological
    std::stringstream ss;
    builder.section()->set_ordering(BlockOrdering::Topological);
    unittest_assert (section->verify(ss)); // invalid
    delete section;
  });

  suite.diff_test("block order without loop becomes topological").run([](Builder& builder, TestData& data) {
    Value* cond = data.input(Type::Bool);

    // build exit block first to make it not natural order
    Block* merge_block = builder.build_block();
    Block* then_block = builder.build_block();
    Block* else_block = builder.build_block();

    builder.build_branch(cond, then_block, else_block);
    builder.move_to_end(then_block);
    builder.build_jump(merge_block);
    builder.move_to_end(else_block);
    builder.build_jump(merge_block);
    builder.move_to_end(merge_block);
    data.output(builder.build_const(Type::Int64, 42));
    builder.build_exit();
    builder.section()->set_ordering(BlockOrdering::None);

    check_block_order(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Bool, flags={}, aliasing=0, offset=0
  Branch %1, true_block=b1, false_block=b2
b1:
  Jump block=b3
b2:
  Jump block=b3
b3:
  Store %0, 42:Int64, flags={}, aliasing=0, offset=8
  Exit
}
)", builder.section());
    assert(builder.section()->ordering() == BlockOrdering::Topological);
  });

  suite.test("cse does not merge distinct allocas").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    builder.move_to_end(builder.build_block({Type::Ptr}));
    Value* a1 = builder.build_alloca(8, 8);
    Value* a2 = builder.build_alloca(8, 8);
    builder.build_store(a1, builder.build_const(Type::Int64, 1), AliasingGroup(0), 0);
    builder.build_store(a2, builder.build_const(Type::Int64, 2), AliasingGroup(0), 0);
    Value* v1 = builder.build_load(a1, Type::Int64, {}, AliasingGroup(0), 0);
    Value* v2 = builder.build_load(a2, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(builder.entry_arg(0), builder.build_add(v1, v2), AliasingGroup(0), 0);
    builder.build_exit();
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Ptr):
  %1 = Alloca size=8, align=8
  %2 = Alloca size=8, align=8
  Store %1, 1:Int64, flags={}, aliasing=0, offset=0
  Store %2, 2:Int64, flags={}, aliasing=0, offset=0
  %5 = Load %1, type=Int64, flags={}, aliasing=0, offset=0
  %6 = Add %5, 2:Int64
  Store %0, %6, flags={}, aliasing=0, offset=0
  Exit
}
)", section);
    delete section;
  });

  suite.test("cse merges across dominator chain").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    Block* b0 = builder.build_block({Type::Int64, Type::Int64, Type::Ptr});
    builder.move_to_end(b0);
    Value* a = b0->arg(0);
    Value* b = b0->arg(1);
    Value* ptr = b0->arg(2);
    builder.build_add(a, b);
    Block* b1 = builder.build_block();
    builder.build_jump(b1);
    builder.move_to_end(b1);
    Block* b2 = builder.build_block();
    builder.build_jump(b2);
    builder.move_to_end(b2);
    Value* sum2 = builder.build_add(b, a);
    builder.build_store(ptr, sum2, AliasingGroup(0), 0);
    builder.build_exit();
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Int64, %1: Int64, %2: Ptr):
  %3 = Add %0, %1
  Jump block=b1
b1:
  Jump block=b2
b2:
  Store %2, %3, flags={}, aliasing=0, offset=0
  Exit
}
)", section);
    delete section;
  });

  suite.test("cse does not merge across sibling branches").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    Block* b0 = builder.build_block({Type::Int64, Type::Int64, Type::Bool, Type::Ptr});
    builder.move_to_end(b0);
    Value* a = b0->arg(0);
    Value* b = b0->arg(1);
    Value* cond = b0->arg(2);
    Value* ptr = b0->arg(3);
    Block* b1 = builder.build_block();
    Block* b2 = builder.build_block();
    Block* b3 = builder.build_block();
    builder.build_branch(cond, b1, b2);

    builder.move_to_end(b1);
    Value* sum1 = builder.build_add(a, b);
    builder.build_store(ptr, sum1, AliasingGroup(0), 0);
    builder.build_jump(b3);

    builder.move_to_end(b2);
    Value* sum2 = builder.build_add(b, a);
    builder.build_store(ptr, sum2, AliasingGroup(0), 8);
    builder.build_jump(b3);

    builder.move_to_end(b3);
    builder.build_exit();
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Int64, %1: Int64, %2: Bool, %3: Ptr):
  Branch %2, true_block=b1, false_block=b2
b1:
  %5 = Add %0, %1
  Store %3, %5, flags={}, aliasing=0, offset=0
  Jump block=b3
b2:
  %8 = Add %1, %0
  Store %3, %8, flags={}, aliasing=0, offset=8
  Jump block=b3
b3:
  Exit
}
)", section);
    delete section;
  });

  suite.test("cse does not merge loads across block boundary").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    Block* b0 = builder.build_block({Type::Bool, Type::Ptr});
    builder.move_to_end(b0);
    Value* cond = b0->arg(0);
    Value* out = b0->arg(1);
    Value* alloca = builder.build_alloca(8, 8);
    builder.build_store(alloca, builder.build_const(Type::Int64, 1), AliasingGroup(0), 0);
    Value* l0 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);

    Block* b1 = builder.build_block();
    Block* b2 = builder.build_block();
    Block* b3 = builder.build_block();
    builder.build_branch(cond, b1, b2);

    builder.move_to_end(b1);
    builder.build_store(alloca, builder.build_const(Type::Int64, 2), AliasingGroup(0), 0);
    Value* l1 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(out, l1, AliasingGroup(0), 0);
    builder.build_jump(b3);

    builder.move_to_end(b2);
    Value* l2 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(out, l2, AliasingGroup(0), 0);
    builder.build_jump(b3);

    builder.move_to_end(b3);
    builder.build_exit();
    (void) l0;
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Bool, %1: Ptr):
  %2 = Alloca size=8, align=8
  Store %2, 1:Int64, flags={}, aliasing=0, offset=0
  Branch %0, true_block=b1, false_block=b2
b1:
  Store %2, 2:Int64, flags={}, aliasing=0, offset=0
  Store %1, 2:Int64, flags={}, aliasing=0, offset=0
  Jump block=b3
b2:
  %8 = Load %2, type=Int64, flags={}, aliasing=0, offset=0
  Store %1, %8, flags={}, aliasing=0, offset=0
  Jump block=b3
b3:
  Exit
}
)", section);
    delete section;
  });

  suite.test("cse does not merge loads across block boundary after call").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    Block* b0 = builder.build_block({Type::Bool, Type::Ptr});
    builder.move_to_end(b0);
    Value* cond = b0->arg(0);
    Value* out = b0->arg(1);
    Value* alloca = builder.build_alloca(8, 8);
    builder.build_store(alloca, builder.build_const(Type::Int64, 1), AliasingGroup(0), 0);
    Value* l0 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);
    Value* callee = section->context().build_symbol(Type::Ptr, "cse_call_invalidation_target");

    Block* b1 = builder.build_block();
    Block* b2 = builder.build_block();
    Block* b3 = builder.build_block();
    builder.build_branch(cond, b1, b2);

    builder.move_to_end(b1);
    builder.build_call(callee, Type::Void, std::vector<Value*>{}, CallConv::Default);
    Value* l1 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(out, l1, AliasingGroup(0), 0);
    builder.build_jump(b3);

    builder.move_to_end(b2);
    Value* l2 = builder.build_load(alloca, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(out, l2, AliasingGroup(0), 0);
    builder.build_jump(b3);

    builder.move_to_end(b3);
    builder.build_exit();
    (void) l0;
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Bool, %1: Ptr):
  %2 = Alloca size=8, align=8
  Store %2, 1:Int64, flags={}, aliasing=0, offset=0
  Branch %0, true_block=b1, false_block=b2
b1:
  Call @cse_call_invalidation_target:Ptr, type=Void, call_conv=Default, flags={}, aliasing=0
  %6 = Load %2, type=Int64, flags={}, aliasing=0, offset=0
  Store %1, %6, flags={}, aliasing=0, offset=0
  Jump block=b3
b2:
  %9 = Load %2, type=Int64, flags={}, aliasing=0, offset=0
  Store %1, %9, flags={}, aliasing=0, offset=0
  Jump block=b3
b3:
  Exit
}
)", section);
    delete section;
  });

  suite.test("cse does not merge a load reused unmodified across a block boundary").run([]() {
    Context context;
    Allocator allocator;
    Section* section = new Section(context, allocator);
    Builder builder(section);
    Block* b0 = builder.build_block({Type::Ptr});
    builder.move_to_end(b0);
    Value* ptr = b0->arg(0);
    Value* l0 = builder.build_load(ptr, Type::Int64, {}, AliasingGroup(0), 0);

    Block* b1 = builder.build_block();
    builder.build_jump(b1);

    builder.move_to_end(b1);
    Value* l1 = builder.build_load(ptr, Type::Int64, {}, AliasingGroup(0), 0);
    builder.build_store(ptr, l1, AliasingGroup(0), 8);
    builder.build_exit();
    (void) l0;
    section->set_ordering(BlockOrdering::Dominator);
    check_cse(R"(section {
b0(%0: Ptr):
  %1 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  Jump block=b1
b1:
  %3 = Load %0, type=Int64, flags={}, aliasing=0, offset=0
  Store %0, %3, flags={}, aliasing=0, offset=8
  Exit
}
)", section);
    delete section;
  });

  suite.test("trace_builder_shared_exits").run(trace_builder_shared_exits);
  suite.test("trace_builder_positive_load_reuse").run(trace_builder_positive_load_reuse);
  suite.test("trace_builder_positive_load_limit").run(trace_builder_positive_load_limit);
  suite.test("trace_builder_positive_store_reuse").run(trace_builder_positive_store_reuse);
  suite.test("trace_builder_positive_wrapping_load").run(trace_builder_positive_wrapping_load);
  suite.test("trace_builder_positive_wrapping_store").run(trace_builder_positive_wrapping_store);
  suite.test("trace_builder_positive_load_seed").run(trace_builder_positive_load_seed);
  suite.test("trace_builder_positive_load_barriers").run(trace_builder_positive_load_barriers);
  suite.test("trace_builder_failure_store_preserves_forwarding").run(trace_builder_failure_store_preserves_forwarding);
  suite.test("trace_builder_cond_store_select_forwarding").run(trace_builder_cond_store_select_forwarding);
  suite.test("trace_builder_cond_load_forwarding").run(trace_builder_cond_load_forwarding);
  suite.test("trace_builder_cond_store_positive_group_forwarding").run(trace_builder_cond_store_positive_group_forwarding);
  suite.test("trace_builder_cond_memory_in_guard").run(trace_builder_cond_memory_in_guard);
  suite.test("trace_builder_cond_memory_add_ptr_folding").run(trace_builder_cond_memory_add_ptr_folding);
  suite.test("trace_builder_cond_load_reuses_exact_load").run(trace_builder_cond_load_reuses_exact_load);
  suite.test("trace_builder_cond_store_volatile_and_wildcard").run(trace_builder_cond_store_volatile_and_wildcard);
  suite.test("trace_builder_cond_store_exact_old_value_from_load").run(trace_builder_cond_store_exact_old_value_from_load);
  suite.test("trace_builder_cond_store_positive_group_invalidation").run(trace_builder_cond_store_positive_group_invalidation);
  suite.test("trace_builder_cond_store_forgets_overlaps").run(trace_builder_cond_store_forgets_overlaps);
  suite.test("dead cond store elim").run(test_dead_cond_store_elim);
  suite.test("trace_builder_failure_load_bypasses_forwarding").run(trace_builder_failure_load_bypasses_forwarding);
  suite.test("trace_builder_false_guard").run(trace_builder_false_guard);

  suite.test("trace_builder_guard_excludes_failure_from_chain").run([]() {
    for (bool expected : {false, true}) {
      Context context;
      Allocator allocator;
      Section section(context, allocator);
      TraceBuilder builder(&section);
      Chain chain;
      builder.set_chain(&chain);
      Block* entry = builder.build_block(std::vector<Type>{Type::Bool});
      builder.move_to_end(entry);
      Value* cond = expected ? entry->arg(0) : builder.build_xor(entry->arg(0), builder.build_const(Type::Bool, 1));
      builder.build_guard_begin(cond);
      builder.build_guard_end();
      Block* success = builder.block();
      builder.build_exit();

      unittest_assert(!section.verify(std::cout));
      unittest_assert(chain.size() == 2);
      unittest_assert(chain.front() == entry);
      unittest_assert(chain.back() == success);
    }
  });

  suite.test("fold clz constant select").run(test_fold_clz_constant_select);
  suite.test("simplify constant enable cond memory").run(test_simplify_constant_enable_cond_memory);
  suite.test("simplifycfg transitive block arguments").run(test_simplifycfg_transitive_block_arguments);

  return suite.finish();
}

void test_fold_clz_constant_select() {
  for (Type type : {Type::Int8, Type::Int16, Type::Int32, Type::Int64}) {
    Context context;
    Allocator allocator;
    Section section(context, allocator);
    Builder builder(&section);
    Block* block = builder.build_block({Type::Bool, type});
    builder.move_to_end(block);
    Value* cond = block->arg(0);
    size_t width = type_width(type);
    uint64_t high = uint64_t(1) << (width - 1);
    for (bool reverse : {false, true}) {
      Value* zero = builder.build_const(type, 0);
      Value* one = builder.build_const(type, 1);
      Value* selected = builder.build_select(cond, reverse ? one : zero, reverse ? zero : one);
      check_fold_constant_select(builder.fold_clz(selected), cond, type,
                                 reverse ? width - 1 : width, reverse ? width : width - 1);
      Value* partial = builder.build_select(cond, reverse ? block->arg(1) : zero,
                                           reverse ? zero : block->arg(1));
      unittest_assert(dynamic_cast<ClzInst*>(builder.fold_clz(partial)));
    }
    for (size_t bit = 1; bit < width; bit++) {
      uint64_t power = uint64_t(1) << bit;
      Value* selected = builder.build_select(cond, builder.build_const(type, power),
                                             builder.build_const(type, power - 1));
      check_fold_constant_select(builder.fold_clz(selected), cond, type,
                                 width - bit - 1, width - bit);
    }
    Value* same_count = builder.build_select(cond, builder.build_const(type, high),
                                             builder.build_const(type, type_mask(type)));
    check_const(builder.fold_clz(same_count), type, 0);
    check_const(builder.fold_clz(builder.build_const(type, 0)), type, width);
  }
}
