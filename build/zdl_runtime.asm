;* zdl_runtime.asm -- the small pieces of code the linker adds to every effect:
;* the Dll_<Name> entry, the OnOff handler and the knob edit handler.
;*
;* Written for this pack; no stock bytes. Earlier builds copied these from
;* stock ZDLs (NoiseGate's Dll, LineSel's handlers, plus __c6xabi_divf,
;* push_rts/pop_rts and call_stub, which no effect calls). The firmware-facing
;* behaviour is kept the same:
;*
;*   Dll(out)      out->count (byte) = 2 + knobs, out[1] = descriptor,
;*                 out[2] = effectTypeImageInfo.
;*   onf(ctx)      on = ctx[31](ctx[0], 0); ctx[7](&params[0], on ? 1.0f : 0.0f, 705.6f)
;*   edit(ctx)     raw = ctx[31](ctx[0], knob_id);
;*                 v = ctx[21](0x3FC00000, 0, 151, 0, raw);
;*                 ctx[7](&params[n], v, 705.6f)       params = ctx[1]
;*
;* Both handlers end in a tail branch to ctx[7] with the caller's B3, as stock
;* does. They keep ctx and params in A10/A11 (saved and restored) instead of
;* calling through __c6xabi_call_stub.
;*
;* The linker patches these sites (16-bit immediates of 32-bit MVK/MVKL/MVKH):
;*   _zdl_dll_count, _zdl_dll_desc_lo/_hi, _zdl_dll_info_lo/_hi,
;*   _zdl_edit_knob (host knob id), _zdl_edit_param (params[] byte offset).
;*
;* Turned into the byte templates in build/linker.py by build/gen_zdl_runtime.py.
;* Every chunk starts on a 32-byte fetch packet and the linker places copies
;* only at 32-byte steps, so the PC-relative ADDKPC returns stay right.

        .nocmp                          ; fixed 32-bit encodings: patch sites stay simple

        .global _zdl_dll, _zdl_onf, _zdl_edit, _zdl_end
        .global _zdl_dll_count, _zdl_dll_desc_lo, _zdl_dll_desc_hi
        .global _zdl_dll_info_lo, _zdl_dll_info_hi
        .global _zdl_edit_knob, _zdl_edit_param

;* ---- Dll_<Name>(A4 = host output struct) ---------------------------------
        .align 32
_zdl_dll:
_zdl_dll_count:
        MVK.S1      0, A0               ; descriptor entry count
_zdl_dll_desc_lo:
        MVKL.S2     0, B0
_zdl_dll_desc_hi:
        MVKH.S2     0, B0
_zdl_dll_info_lo:
        MVKL.S1     0, A1
_zdl_dll_info_hi:
        MVKH.S1     0, A1
        B.S2        B3
        STB.D1T1    A0, *A4
        STW.D1T2    B0, *+A4[1]
        STW.D1T1    A1, *+A4[2]
        NOP         2

;* ---- OnOff handler(A4 = ctx) ---------------------------------------------
        .align 32
_zdl_onf:
        STW.D2T2    B3, *B15--[4]       ; 16-byte frame keeps B15 8-byte aligned
        STW.D2T1    A10, *+B15[3]
        STW.D2T1    A11, *+B15[2]
        MV.L1       A4, A10             ; A10 = ctx
        LDW.D1T2    *+A10[31], B0       ; read-control callback
        LDW.D1T1    *A10, A4
        LDW.D1T1    *+A10[1], A11       ; A11 = params
        MVK.S2      0, B4               ; control 0 = on/off
        NOP         3
        B.S2        B0
        ADDKPC.S2   _zdl_onf_ret, B3, 4
_zdl_onf_ret:
        LDW.D1T2    *+A10[7], B0        ; set-param callback
        MV.L1       A4, A1
        ZERO.L2     B4                  ; 0.0f
  [A1]  MVKH.S2     0x3f800000, B4      ; 1.0f when on
        MV.L1       A11, A4             ; &params[0]
        MVKL.S1     0x44306666, A6      ; 705.6f, as stock
        MVKH.S1     0x44306666, A6
        LDW.D2T1    *+B15[3], A10
        LDW.D2T1    *+B15[2], A11
        LDW.D2T2    *++B15[4], B3
        NOP         4
        B.S2        B0                  ; tail call, returns to our caller
        NOP         5

;* ---- knob edit handler(A4 = ctx); one patched copy per knob ---------------
        .align 32
_zdl_edit:
        STW.D2T2    B3, *B15--[4]
        STW.D2T1    A10, *+B15[3]
        STW.D2T1    A11, *+B15[2]
        MV.L1       A4, A10             ; A10 = ctx
        LDW.D1T2    *+A10[31], B0       ; read-control callback
        LDW.D1T1    *A10, A4
        LDW.D1T1    *+A10[1], A11       ; A11 = params
_zdl_edit_knob:
        MVK.S2      0, B4               ; host knob id (knob i -> i + 2)
        NOP         3
        B.S2        B0
        ADDKPC.S2   _zdl_edit_ret1, B3, 4
_zdl_edit_ret1:
        LDW.D1T2    *+A10[21], B0       ; value-convert callback
        MV.L1       A4, A8              ; arg 5: raw control value
        MVKL.S1     0x3fc00000, A4      ; arg 1..4 as stock passes them
        MVKH.S1     0x3fc00000, A4
        ZERO.L2     B4
        MVK.S1      151, A6
        ZERO.L2     B6
        B.S2        B0
        ADDKPC.S2   _zdl_edit_ret2, B3, 4
_zdl_edit_ret2:
        LDW.D1T2    *+A10[7], B0        ; set-param callback
        MV.L2X      A4, B4              ; converted value
_zdl_edit_param:
        MVK.S1      0, A5               ; params[] byte offset (knob i -> 20 + 4i)
        ADD.L1      A11, A5, A4
        MVKL.S1     0x44306666, A6
        MVKH.S1     0x44306666, A6
        LDW.D2T1    *+B15[3], A10
        LDW.D2T1    *+B15[2], A11
        LDW.D2T2    *++B15[4], B3
        NOP         4
        B.S2        B0
        NOP         5
        .align 32
_zdl_end:
