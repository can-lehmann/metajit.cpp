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

#ifndef ternop_x86_inst
#define ternop_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef binop_x86_inst
#define binop_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef cond_store_x86_inst
#define cond_store_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef rev_binop_x86_inst
#define rev_binop_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef imm_binop_x86_inst
#define imm_binop_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef jmp_x86_inst
#define jmp_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef unop_x86_inst
#define unop_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef op0_x86_inst
#define op0_x86_inst(name, lowercase, usedef, is_64_bit, opcode) x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#ifndef x86_inst
#define x86_inst(name, lowercase, usedef, is_64_bit, opcode)
#endif

#define mov_usedef { use(rm); def(reg); }
#define mov_mem_usedef { use(reg); def(rm); }
#define binop_usedef { use(reg); use(rm); def(reg); }
#define binop_mem_usedef { use(reg); use(rm); def(rm); }
#define imm_usedef { use(rm); def(rm); }
#define cmp_usedef { use(reg); use(rm); }
#define cmp_imm_usedef { use(rm); }

unop_x86_inst(PseudoUse, pseudo_use, { use(rm); }, false, { })

binop_x86_inst(Mov8, mov8, mov_usedef, false, { rex(); byte(0x8a); modrm(); })
binop_x86_inst(Mov16, mov16, mov_usedef, false, { byte(0x66); rex_opt(); byte(0x8b); modrm(); })
binop_x86_inst(Mov32, mov32, mov_usedef, false, { rex_opt(); byte(0x8b); modrm(); })
binop_x86_inst(Mov64, mov64, mov_usedef, true, { rex_w(); byte(0x8b); modrm(); })

rev_binop_x86_inst(Mov8Mem, mov8_mem, mov_mem_usedef, false, { rex(); byte(0x88); modrm(); })
rev_binop_x86_inst(Mov16Mem, mov16_mem, mov_mem_usedef, false, { byte(0x66); rex_opt(); byte(0x89); modrm(); })
rev_binop_x86_inst(Mov32Mem, mov32_mem, mov_mem_usedef, false, { rex_opt(); byte(0x89); modrm(); })
rev_binop_x86_inst(Mov64Mem, mov64_mem, mov_mem_usedef, true, { rex_w(); byte(0x89); modrm(); })

ternop_x86_inst(CondMovZX8To64, cond_movzx8to64, { use(vvvv); use(rm); def(reg); }, false, { size_t skip = cond_begin(); rex_w(); byte(0x0f); byte(0xb6); modrm(); cond_end(skip); })
ternop_x86_inst(CondMovZX16To64, cond_movzx16to64, { use(vvvv); use(rm); def(reg); }, false, { size_t skip = cond_begin(); rex_w(); byte(0x0f); byte(0xb7); modrm(); cond_end(skip); })
ternop_x86_inst(CondMov32, cond_mov32, { use(vvvv); use(rm); def(reg); }, false, { size_t skip = cond_begin(); rex_opt(); byte(0x8b); modrm(); cond_end(skip); })
ternop_x86_inst(CondMov64, cond_mov64, { use(vvvv); use(rm); def(reg); }, true, { size_t skip = cond_begin(); rex_w(); byte(0x8b); modrm(); cond_end(skip); })
ternop_x86_inst(CondMovSS, cond_movss, { use(vvvv); use(rm); def(reg); }, false, { size_t skip = cond_begin(); byte(0xf3); rex_opt(); byte(0x0f); byte(0x10); modrm(); cond_end(skip); })
ternop_x86_inst(CondMovSD, cond_movsd, { use(vvvv); use(rm); def(reg); }, true, { size_t skip = cond_begin(); byte(0xf2); rex_opt(); byte(0x0f); byte(0x10); modrm(); cond_end(skip); })

cond_store_x86_inst(CondMov8Mem, cond_mov8_mem, { use(vvvv); use(reg); use(rm); }, false, { size_t skip = cond_begin(); rex(); byte(0x88); modrm(); cond_end(skip); })
cond_store_x86_inst(CondMov16Mem, cond_mov16_mem, { use(vvvv); use(reg); use(rm); }, false, { size_t skip = cond_begin(); byte(0x66); rex_opt(); byte(0x89); modrm(); cond_end(skip); })
cond_store_x86_inst(CondMov32Mem, cond_mov32_mem, { use(vvvv); use(reg); use(rm); }, false, { size_t skip = cond_begin(); rex_opt(); byte(0x89); modrm(); cond_end(skip); })
cond_store_x86_inst(CondMov64Mem, cond_mov64_mem, { use(vvvv); use(reg); use(rm); }, true, { size_t skip = cond_begin(); rex_w(); byte(0x89); modrm(); cond_end(skip); })
cond_store_x86_inst(CondMovSSMem, cond_movss_mem, { use(vvvv); use(reg); use(rm); }, false, { size_t skip = cond_begin(); byte(0xf3); rex_opt(); byte(0x0f); byte(0x11); modrm(); cond_end(skip); })
cond_store_x86_inst(CondMovSDMem, cond_movsd_mem, { use(vvvv); use(reg); use(rm); }, true, { size_t skip = cond_begin(); byte(0xf2); rex_opt(); byte(0x0f); byte(0x11); modrm(); cond_end(skip); })

imm_binop_x86_inst(Mov8Imm, mov8_imm, { def(rm); }, true, { reg = Reg::phys(0); rex(); byte(0xc6); modrm(); imm_n(1); })
imm_binop_x86_inst(Mov16Imm, mov16_imm, { def(rm); }, true, { reg = Reg::phys(0); byte(0x66); rex_opt(); byte(0xc7); modrm(); imm_n(2); })
imm_binop_x86_inst(Mov32Imm, mov32_imm, { def(rm); }, true, { reg = Reg::phys(0); rex_opt(); byte(0xc7); modrm(); imm_n(4); })
imm_binop_x86_inst(Mov64Imm, mov64_imm, { def(rm); }, true, { reg = Reg::phys(0); rex_w(); byte(0xc7); modrm(); imm_n(4); })
x86_inst(Mov64Imm64, mov64_imm64, { def(rm); }, true, { rex_w(); byte(0xb8 + (std::get<Reg>(rm).id() & 0b111)); imm_n(8); })

unop_x86_inst(Bswap32, bswap32, imm_usedef, false, { rex_opt(); byte(0x0f); byte(0xc8 + (std::get<Reg>(rm).id() & 0b111)); })
unop_x86_inst(Bswap64, bswap64, imm_usedef, true, { rex_w(); byte(0x0f); byte(0xc8 + (std::get<Reg>(rm).id() & 0b111)); })

binop_x86_inst(Xchg64, xchg64, { use(reg); use(rm); def(reg); def(rm); }, true, { rex_w(); byte(0x87); modrm(); })

binop_x86_inst(MovSX8To64, movsx8to64, mov_usedef, false, { rex_w(); byte(0x0f); byte(0xbe); modrm(); })
binop_x86_inst(MovSX16To64, movsx16to64, mov_usedef, false, { rex_w(); byte(0x0f); byte(0xbf); modrm(); })
binop_x86_inst(MovSX32To64, movsx32to64, mov_usedef, false, { rex_w(); byte(0x63); modrm(); })

binop_x86_inst(MovZX8To64, movzx8to64, mov_usedef, false, { rex_w(); byte(0x0f); byte(0xb6); modrm(); })
binop_x86_inst(MovZX16To64, movzx16to64, mov_usedef, false, { rex_w(); byte(0x0f); byte(0xb7); modrm(); })

x86_inst(Lea32, lea32, { use(rm); def(reg); }, false, { rex_opt(); byte(0x8d); modrm(); })
x86_inst(Lea64, lea64, { use(rm); def(reg); }, true, { rex_w(); byte(0x8d); modrm(); })

binop_x86_inst(Add64, add64, binop_usedef, true, { rex_w(); byte(0x03); modrm(); })
binop_x86_inst(Sub64, sub64, binop_usedef, true, { rex_w(); byte(0x2b); modrm(); })
unop_x86_inst(Neg64, neg64, imm_usedef, true, { reg = Reg::phys(3); rex_w(); byte(0xf7); modrm(); })
binop_x86_inst(IMul64, imul64, binop_usedef, true, { rex_w(); byte(0x0f); byte(0xaf); modrm(); })
x86_inst(Rorx32, rorx32, mov_usedef, false, { byte(0xc4); byte(((~reg_extensions() & 7) << 5) | 3); byte(0x7b); byte(0xf0); modrm(); imm_n(1); })
x86_inst(Rorx64, rorx64, mov_usedef, true, { byte(0xc4); byte(((~reg_extensions() & 7) << 5) | 3); byte(0xfb); byte(0xf0); modrm(); imm_n(1); })
x86_inst(IMul64Imm, imul64_imm, mov_usedef, true, { rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x6b : 0x69); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })
unop_x86_inst(Mul64, mul64, { use(rm); }, true, { reg = Reg::phys(4); rex_w(); byte(0xf7); modrm(); })

unop_x86_inst(Div8, div8, { use(rm); }, true, { reg = Reg::phys(6); rex(); byte(0xf6); modrm(); })
unop_x86_inst(Div16, div16, { use(rm); }, true, { reg = Reg::phys(6); byte(0x66); rex_opt(); byte(0xf7); modrm(); })
unop_x86_inst(Div32, div32, { use(rm); }, true, { reg = Reg::phys(6); rex_opt(); byte(0xf7); modrm(); })
unop_x86_inst(Div64, div64, { use(rm); }, true, { reg = Reg::phys(6); rex_w(); byte(0xf7); modrm(); })

unop_x86_inst(IDiv8, idiv8, { use(rm); }, true, { reg = Reg::phys(7); rex(); byte(0xf6); modrm(); })
unop_x86_inst(IDiv16, idiv16, { use(rm); }, true, { reg = Reg::phys(7); byte(0x66); rex_opt(); byte(0xf7); modrm(); })
unop_x86_inst(IDiv32, idiv32, { use(rm); }, true, { reg = Reg::phys(7); rex_opt(); byte(0xf7); modrm(); })
unop_x86_inst(IDiv64, idiv64, { use(rm); }, true, { reg = Reg::phys(7); rex_w(); byte(0xf7); modrm(); })

unop_x86_inst(Cwd, cwd, {}, true, { byte(0x66); byte(0x99); })
unop_x86_inst(Cdq, cdq, {}, true, { byte(0x99); })
unop_x86_inst(Cqo, cqo, {}, true, { rex_w(); byte(0x99); })

rev_binop_x86_inst(Add8Mem, add8_mem, binop_mem_usedef, true, { rex(); byte(0x00); modrm(); })
rev_binop_x86_inst(Add16Mem, add16_mem, binop_mem_usedef, true, { byte(0x66); rex_opt(); byte(0x01); modrm(); })
rev_binop_x86_inst(Add32Mem, add32_mem, binop_mem_usedef, true, { rex_opt(); byte(0x01); modrm(); })
rev_binop_x86_inst(Add64Mem, add64_mem, binop_mem_usedef, true, { rex_w(); byte(0x01); modrm(); })

imm_binop_x86_inst(Add64Imm, add64_imm, imm_usedef, true, { reg = Reg::phys(0); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Sub64Imm, sub64_imm, imm_usedef, true, { reg = Reg::phys(5); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })

ternop_x86_inst(Andn32, andn32, { use(vvvv); use(rm); def(reg); }, false, { vex(false, 0); byte(0xf2); modrm(); })
ternop_x86_inst(Andn64, andn64, { use(vvvv); use(rm); def(reg); }, true, { vex(true, 0); byte(0xf2); modrm(); })
ternop_x86_inst(Bextr32, bextr32, { use(vvvv); use(rm); def(reg); }, false, { vex(false, 0); byte(0xf7); modrm(); })
ternop_x86_inst(Bextr64, bextr64, { use(vvvv); use(rm); def(reg); }, true, { vex(true, 0); byte(0xf7); modrm(); })
ternop_x86_inst(Sarx32, sarx32, { use(vvvv); use(rm); def(reg); }, false, { vex(false, 2); byte(0xf7); modrm(); })
ternop_x86_inst(Sarx64, sarx64, { use(vvvv); use(rm); def(reg); }, true, { vex(true, 2); byte(0xf7); modrm(); })
ternop_x86_inst(Shlx32, shlx32, { use(vvvv); use(rm); def(reg); }, false, { vex(false, 1); byte(0xf7); modrm(); })
ternop_x86_inst(Shlx64, shlx64, { use(vvvv); use(rm); def(reg); }, true, { vex(true, 1); byte(0xf7); modrm(); })
ternop_x86_inst(Shrx32, shrx32, { use(vvvv); use(rm); def(reg); }, false, { vex(false, 3); byte(0xf7); modrm(); })
ternop_x86_inst(Shrx64, shrx64, { use(vvvv); use(rm); def(reg); }, true, { vex(true, 3); byte(0xf7); modrm(); })

binop_x86_inst(And32, and32, binop_usedef, false, { rex_opt(); byte(0x23); modrm(); })
binop_x86_inst(Or32, or32, binop_usedef, false, { rex_opt(); byte(0x0b); modrm(); })
binop_x86_inst(Xor32, xor32, binop_usedef, false, { rex_opt(); byte(0x33); modrm(); })

binop_x86_inst(And64, and64, binop_usedef, true, { rex_w(); byte(0x23); modrm(); })
binop_x86_inst(Or64, or64, binop_usedef, true, { rex_w(); byte(0x0b); modrm(); })
binop_x86_inst(Xor64, xor64, binop_usedef, true, { rex_w(); byte(0x33); modrm(); })

imm_binop_x86_inst(And32Imm, and32_imm, imm_usedef, false, { reg = Reg::phys(4); rex_opt(); byte(is_sext_imm8<int32_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int32_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Or32Imm, or32_imm, imm_usedef, false, { reg = Reg::phys(1); rex_opt(); byte(is_sext_imm8<int32_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int32_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Xor32Imm, xor32_imm, imm_usedef, false, { reg = Reg::phys(6); rex_opt(); byte(is_sext_imm8<int32_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int32_t>(imm.value()) ? 1 : 4); })

imm_binop_x86_inst(And64Imm, and64_imm, imm_usedef, true, { reg = Reg::phys(4); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Or64Imm, or64_imm, imm_usedef, true, { reg = Reg::phys(1); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Xor64Imm, xor64_imm, imm_usedef, true, { reg = Reg::phys(6); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })

unop_x86_inst(Shl32, shl32, imm_usedef, false, { reg = Reg::phys(4); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Shl64, shl64, imm_usedef, true, { reg = Reg::phys(4); rex_w(); byte(0xd3); modrm(); })

unop_x86_inst(Rol8, rol8, imm_usedef, true, { reg = Reg::phys(0); rex(); byte(0xd2); modrm(); })
unop_x86_inst(Rol16, rol16, imm_usedef, true, { reg = Reg::phys(0); byte(0x66); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Rol32, rol32, imm_usedef, true, { reg = Reg::phys(0); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Rol64, rol64, imm_usedef, true, { reg = Reg::phys(0); rex_w(); byte(0xd3); modrm(); })
imm_binop_x86_inst(Rol8Imm, rol8_imm, imm_usedef, true, { reg = Reg::phys(0); rex(); if (imm.value() == 1) { byte(0xd0); modrm(); } else { byte(0xc0); modrm(); imm_n(1); } })
imm_binop_x86_inst(Rol16Imm, rol16_imm, imm_usedef, true, { reg = Reg::phys(0); byte(0x66); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Rol32Imm, rol32_imm, imm_usedef, true, { reg = Reg::phys(0); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Rol64Imm, rol64_imm, imm_usedef, true, { reg = Reg::phys(0); rex_w(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })

unop_x86_inst(Ror8, ror8, imm_usedef, true, { reg = Reg::phys(1); rex(); byte(0xd2); modrm(); })
unop_x86_inst(Ror16, ror16, imm_usedef, true, { reg = Reg::phys(1); byte(0x66); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Ror32, ror32, imm_usedef, true, { reg = Reg::phys(1); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Ror64, ror64, imm_usedef, true, { reg = Reg::phys(1); rex_w(); byte(0xd3); modrm(); })
imm_binop_x86_inst(Ror8Imm, ror8_imm, imm_usedef, true, { reg = Reg::phys(1); rex(); if (imm.value() == 1) { byte(0xd0); modrm(); } else { byte(0xc0); modrm(); imm_n(1); } })
imm_binop_x86_inst(Ror16Imm, ror16_imm, imm_usedef, true, { reg = Reg::phys(1); byte(0x66); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Ror32Imm, ror32_imm, imm_usedef, true, { reg = Reg::phys(1); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Ror64Imm, ror64_imm, imm_usedef, true, { reg = Reg::phys(1); rex_w(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })

unop_x86_inst(Shr8, shr8, imm_usedef, true, { reg = Reg::phys(5); rex(); byte(0xd2); modrm(); })
unop_x86_inst(Shr16, shr16, imm_usedef, true, { reg = Reg::phys(5); byte(0x66); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Shr32, shr32, imm_usedef, true, { reg = Reg::phys(5); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Shr64, shr64, imm_usedef, true, { reg = Reg::phys(5); rex_w(); byte(0xd3); modrm(); })

unop_x86_inst(Sar8, sar8, imm_usedef, true, { reg = Reg::phys(7); rex(); byte(0xd2); modrm(); })
unop_x86_inst(Sar16, sar16, imm_usedef, true, { reg = Reg::phys(7); byte(0x66); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Sar32, sar32, imm_usedef, true, { reg = Reg::phys(7); rex_opt(); byte(0xd3); modrm(); })
unop_x86_inst(Sar64, sar64, imm_usedef, true, { reg = Reg::phys(7); rex_w(); byte(0xd3); modrm(); })

imm_binop_x86_inst(Shl32Imm, shl32_imm, imm_usedef, false, { reg = Reg::phys(4); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Shl64Imm, shl64_imm, imm_usedef, true, { reg = Reg::phys(4); rex_w(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })

imm_binop_x86_inst(Shr8Imm, shr8_imm, imm_usedef, true, { reg = Reg::phys(5); rex(); if (imm.value() == 1) { byte(0xd0); modrm(); } else { byte(0xc0); modrm(); imm_n(1); } })
imm_binop_x86_inst(Shr16Imm, shr16_imm, imm_usedef, true, { reg = Reg::phys(5); byte(0x66); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Shr32Imm, shr32_imm, imm_usedef, true, { reg = Reg::phys(5); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Shr64Imm, shr64_imm, imm_usedef, true, { reg = Reg::phys(5); rex_w(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })

imm_binop_x86_inst(Sar8Imm, sar8_imm, imm_usedef, true, { reg = Reg::phys(7); rex(); if (imm.value() == 1) { byte(0xd0); modrm(); } else { byte(0xc0); modrm(); imm_n(1); } })
imm_binop_x86_inst(Sar16Imm, sar16_imm, imm_usedef, true, { reg = Reg::phys(7); byte(0x66); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Sar32Imm, sar32_imm, imm_usedef, true, { reg = Reg::phys(7); rex_opt(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })
imm_binop_x86_inst(Sar64Imm, sar64_imm, imm_usedef, true, { reg = Reg::phys(7); rex_w(); if (imm.value() == 1) { byte(0xd1); modrm(); } else { byte(0xc1); modrm(); imm_n(1); } })

rev_binop_x86_inst(Cmp8, cmp8, cmp_usedef, false, { rex(); byte(0x38); modrm(); })
rev_binop_x86_inst(Cmp16, cmp16, cmp_usedef, false, { byte(0x66); rex_opt(); byte(0x39); modrm(); })
rev_binop_x86_inst(Cmp32, cmp32, cmp_usedef, false, { rex_opt(); byte(0x39); modrm(); })
rev_binop_x86_inst(Cmp64, cmp64, cmp_usedef, true, { rex_w(); byte(0x39); modrm(); })

imm_binop_x86_inst(Cmp8Imm, cmp8_imm, cmp_imm_usedef, false, { reg = Reg::phys(7); rex(); byte(0x80); modrm(); imm_n(1); })
imm_binop_x86_inst(Cmp16Imm, cmp16_imm, cmp_imm_usedef, false, { reg = Reg::phys(7); byte(0x66); rex_opt(); byte(is_sext_imm8<int16_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int16_t>(imm.value()) ? 1 : 2); })
imm_binop_x86_inst(Cmp32Imm, cmp32_imm, cmp_imm_usedef, false, { reg = Reg::phys(7); rex_opt(); byte(is_sext_imm8<int32_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int32_t>(imm.value()) ? 1 : 4); })
imm_binop_x86_inst(Cmp64Imm, cmp64_imm, cmp_imm_usedef, true, { reg = Reg::phys(7); rex_w(); byte(is_sext_imm8<int64_t>(imm.value()) ? 0x83 : 0x81); modrm(); imm_n(is_sext_imm8<int64_t>(imm.value()) ? 1 : 4); })

binop_x86_inst(Test8, test8, cmp_usedef, false, { rex(); byte(0x84); modrm(); })
binop_x86_inst(Test64, test64, cmp_usedef, true, { rex_w(); byte(0x85); modrm(); })
imm_binop_x86_inst(Test8Imm, test8_imm, cmp_imm_usedef, false, { reg = Reg::phys(0); rex(); byte(0xf6); modrm(); imm_n(1); })

unop_x86_inst(SetE8, sete8, { def(rm); }, false, { rex(); byte(0x0f); byte(0x94); modrm(); })
unop_x86_inst(SetL8, setl8, { def(rm); }, false, { rex(); byte(0x0f); byte(0x9c); modrm(); })
unop_x86_inst(SetB8, setb8, { def(rm); }, false, { rex(); byte(0x0f); byte(0x92); modrm(); })
unop_x86_inst(SetA8, seta8, { def(rm); }, false, { rex(); byte(0x0f); byte(0x97); modrm(); })

binop_x86_inst(Bsr64, bsr64, { use(rm); def(reg); }, true, { rex_w(); byte(0x0f); byte(0xbd); modrm(); })

binop_x86_inst(Lzcnt32, lzcnt32, { use(rm); def(reg); }, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0xbd); modrm(); })
binop_x86_inst(Lzcnt64, lzcnt64, { use(rm); def(reg); }, true, { byte(0xf3); rex_w(); byte(0x0f); byte(0xbd); modrm(); })
binop_x86_inst(Popcnt16, popcnt16, { use(rm); def(reg); }, true, { byte(0x66); byte(0xf3); rex_opt(); byte(0x0f); byte(0xb8); modrm(); })
binop_x86_inst(Popcnt32, popcnt32, { use(rm); def(reg); }, true, { byte(0xf3); rex_opt(); byte(0x0f); byte(0xb8); modrm(); })
binop_x86_inst(Popcnt64, popcnt64, { use(rm); def(reg); }, true, { byte(0xf3); rex_w(); byte(0x0f); byte(0xb8); modrm(); })

binop_x86_inst(CMovNZ32, cmovnz32, binop_usedef, false, { rex_opt(); byte(0x0f); byte(0x45); modrm(); })
binop_x86_inst(CMovNZ64, cmovnz64, binop_usedef, true, { rex_w(); byte(0x0f); byte(0x45); modrm(); })
binop_x86_inst(CMovE32, cmove32, binop_usedef, false, { rex_opt(); byte(0x0f); byte(0x44); modrm(); })
binop_x86_inst(CMovE64, cmove64, binop_usedef, true, { rex_w(); byte(0x0f); byte(0x44); modrm(); })
binop_x86_inst(CMovL32, cmovl32, binop_usedef, false, { rex_opt(); byte(0x0f); byte(0x4c); modrm(); })
binop_x86_inst(CMovL64, cmovl64, binop_usedef, true, { rex_w(); byte(0x0f); byte(0x4c); modrm(); })
binop_x86_inst(CMovB32, cmovb32, binop_usedef, false, { rex_opt(); byte(0x0f); byte(0x42); modrm(); })
binop_x86_inst(CMovB64, cmovb64, binop_usedef, true, { rex_w(); byte(0x0f); byte(0x42); modrm(); })

jmp_x86_inst(Jmp, jmp, {}, true, { byte(0xe9); imm_n(4); })
jmp_x86_inst(JNE, jne, {}, true, { byte(0x0f); byte(0x85); imm_n(4); })
jmp_x86_inst(JE, je, {}, true, { byte(0x0f); byte(0x84); imm_n(4); })
jmp_x86_inst(JL, jl, {}, true, { byte(0x0f); byte(0x8c); imm_n(4); })
jmp_x86_inst(JGE, jge, {}, true, { byte(0x0f); byte(0x8d); imm_n(4); })
jmp_x86_inst(JB, jb, {}, true, { byte(0x0f); byte(0x82); imm_n(4); })
jmp_x86_inst(JAE, jae, {}, true, { byte(0x0f); byte(0x83); imm_n(4); })

op0_x86_inst(Ret, ret, {}, true, { byte(0xc3); })

op0_x86_inst(CallArgs, call_args, {}, false, { })
op0_x86_inst(Call, call, { use(rm); }, true, { reg = Reg::phys(2); rex_w(); byte(0xff); modrm(); })
x86_inst(TailJump, tail_jump, { use(rm); }, true, { reg = Reg::phys(4); rex_w(); byte(0xff); modrm(); })

x86_inst(Comment, comment, {}, false, { })

x86_inst(ReentryPoint, reentry_point_marker, {}, false, { })

binop_x86_inst(AddSS, addss, binop_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x58); modrm(); })
binop_x86_inst(SubSS, subss, binop_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x5c); modrm(); })
binop_x86_inst(MulSS, mulss, binop_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x59); modrm(); })
binop_x86_inst(DivSS, divss, binop_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x5e); modrm(); })

binop_x86_inst(AddSD, addsd, binop_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x58); modrm(); })
binop_x86_inst(SubSD, subsd, binop_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x5c); modrm(); })
binop_x86_inst(MulSD, mulsd, binop_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x59); modrm(); })
binop_x86_inst(DivSD, divsd, binop_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x5e); modrm(); })

binop_x86_inst(MovSS, movss, mov_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x10); modrm(); })
binop_x86_inst(MovSD, movsd, mov_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x10); modrm(); })

rev_binop_x86_inst(MovSSMem, movss_mem, mov_mem_usedef, false, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x11); modrm(); })
rev_binop_x86_inst(MovSDMem, movsd_mem, mov_mem_usedef, true, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x11); modrm(); })

binop_x86_inst(MovD, movd, mov_usedef, false, { byte(0x66); rex_opt(); byte(0x0f); byte(0x6e); modrm(); })
binop_x86_inst(MovQ, movq, mov_usedef, true, { byte(0x66); rex_w(); byte(0x0f); byte(0x6e); modrm(); })
rev_binop_x86_inst(MovQToGP, movq_to_gp, mov_mem_usedef, true, { byte(0x66); rex_w(); byte(0x0f); byte(0x7e); modrm(); })

binop_x86_inst(UComISS, ucomiss, binop_usedef, false, { rex_opt(); byte(0x0f); byte(0x2e); modrm(); })
binop_x86_inst(UComISD, ucomisd, binop_usedef, true, { byte(0x66); rex_opt(); byte(0x0f); byte(0x2e); modrm(); })

binop_x86_inst(CvtSS2SD, cvtss2sd, mov_usedef, true, { byte(0xf3); rex_opt(); byte(0x0f); byte(0x5a); modrm(); })
binop_x86_inst(CvtSD2SS, cvtsd2ss, mov_usedef, false, { byte(0xf2); rex_opt(); byte(0x0f); byte(0x5a); modrm(); })

binop_x86_inst(CvtSI2SD, cvtsi2sd, mov_usedef, true, { byte(0xf2); rex_w(); byte(0x0f); byte(0x2a); modrm(); })
binop_x86_inst(CvtSI2SS, cvtsi2ss, mov_usedef, true, { byte(0xf3); rex_w(); byte(0x0f); byte(0x2a); modrm(); })
binop_x86_inst(CvtTSD2SI, cvttsd2si, mov_usedef, true, { byte(0xf2); rex_w(); byte(0x0f); byte(0x2c); modrm(); })
binop_x86_inst(CvtTSS2SI, cvttss2si, mov_usedef, true, { byte(0xf3); rex_w(); byte(0x0f); byte(0x2c); modrm(); })

imm_binop_x86_inst(Test32Imm, test32_imm, cmp_imm_usedef, false, { reg = Reg::phys(0); rex_opt(); byte(0xf7); modrm(); imm_n(4); })
imm_binop_x86_inst(Test64Imm, test64_imm, cmp_imm_usedef, true, { reg = Reg::phys(0); rex_w(); byte(0xf7); modrm(); imm_n(4); })

#undef ternop_x86_inst
#undef x86_inst
#undef binop_x86_inst
#undef cond_store_x86_inst
#undef rev_binop_x86_inst
#undef imm_binop_x86_inst
#undef jmp_x86_inst
#undef unop_x86_inst
#undef op0_x86_inst
