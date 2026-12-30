// SPDX-License-Identifier: MIT
//
// Instructions of the ESP32-S3 that LLVM's Xtensa tables do not have yet, in
// the form of those tables. The encodings were found by running the
// assembler and objdump of Espressif's toolchain as programs, and
// test/compare_objdump.py compares them again.

// Two cores: load with acquire, store with release.
def L32AI : RRI8_Inst<0x02, (outs AR:$t), (ins mem32:$addr),
                     "l32ai\t$t, $addr", []> {
  bits<12> addr;

  let mayLoad = 1;
  let r = 0x0b;
  let imm8{7-0} = addr{11-4};
  let s{3-0} = addr{3-0};
}

def S32RI : RRI8_Inst<0x02, (outs), (ins AR:$t, mem32:$addr),
                     "s32ri\t$t, $addr", []> {
  bits<12> addr;

  let mayStore = 1;
  let r = 0x0f;
  let imm8{7-0} = addr{11-4};
  let s{3-0} = addr{3-0};
}

// A store that does not wait for the bus.
def S32NB : RRI4_Inst<0x00, 0x09, (outs), (ins AR:$t, mem32n:$addr),
                     "s32nb\t$t, $addr", []> {
  bits<8> addr;

  let mayStore = 1;
  let r{3-0} = addr{7-4};
  let s{3-0} = addr{3-0};
  let imm4 = 0x5;
}

def SALT : RRR_Inst<0x00, 0x02, 0x07, (outs AR:$r), (ins AR:$s, AR:$t),
                   "salt\t$r, $s, $t", []>;
def SALTU : RRR_Inst<0x00, 0x02, 0x06, (outs AR:$r), (ins AR:$s, AR:$t),
                    "saltu\t$r, $s, $t", []>;

def SSA8B : RRR_Inst<0x00, 0x00, 0x04, (outs), (ins AR:$s),
                    "ssa8b\t$s", []> {
  let r = 0x3;
  let t = 0x0;
}

// External registers.
def RER : RRR_Inst<0x00, 0x00, 0x04, (outs AR:$t), (ins AR:$s),
                  "rer\t$t, $s", []> {
  let r = 0x6;
}
def WER : RRR_Inst<0x00, 0x00, 0x04, (outs), (ins AR:$t, AR:$s),
                  "wer\t$t, $s", []> {
  let r = 0x7;
}

def SIMCALL : RRR_Inst<0x00, 0x00, 0x00, (outs), (ins),
                      "simcall", []> {
  let r = 0x5;
  let s = 0x1;
  let t = 0x0;
}

// The vector registers, for saving and restoring them.
class LoadStoreQR<bits<4> oper, dag outs, dag ins, string instrAsm>
    : EE_Inst24<outs, ins, instrAsm#"\t$qr, $as, $imm", []>,
      Requires<[HasESP32S3Ops]> {
  bits<3> qr;
  bits<4> as;
  bits<4> imm;

  let Inst{23-22} = 0x3;
  let Inst{21-20} = qr{2-1};
  let Inst{19-16} = 0xd;
  let Inst{15} = qr{0};
  let Inst{14-12} = oper;
  let Inst{11-8} = imm;
  let Inst{7-4} = as;
  let Inst{3-0} = 0x4;
}

def LD_QR : LoadStoreQR<0x2, (outs QR:$qr), (ins AR:$as, offset_16_16:$imm),
                        "ld.qr"> {
  let mayLoad = 1;
}
def ST_QR : LoadStoreQR<0x6, (outs), (ins QR:$qr, AR:$as, offset_16_16:$imm),
                        "st.qr"> {
  let mayStore = 1;
}
