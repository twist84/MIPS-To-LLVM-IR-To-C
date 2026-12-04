"""Compare ORC with the normal native DLL using the same generated EE IR.

Null-runtime scalar fixture only. Diagnostic imports are test callbacks,
never proposed substitutes for actual runtime helpers during gameplay.
"""
import ctypes
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools_r5900"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "smoke"))
from ee_orc_session import OrcSession
from ee_diagnostic_stubs import _guest_v0_trace_stub, _guest_store_trace_stub


def address(function):
    return ctypes.cast(function, ctypes.c_void_p).value


def rejects(action, expected):
    try:
        action()
    except ValueError as error:
        assert expected in str(error), str(error)
    else:
        raise AssertionError("unexpected JIT admission")


def verify_orc(ir, library, state_type, make_state):
    entry = 0x00120000
    symbol = "guest_scalar_compare_test"
    resolve = library.ee_game_resolve_entry
    resolve.argtypes = [ctypes.c_uint32]
    resolve.restype = ctypes.c_void_p
    native_address = resolve(entry)
    assert native_address
    invoke = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.POINTER(state_type), ctypes.c_void_p)
    native = invoke(native_address)
    imports = {
        "ee_trace_guest_v0_write": address(_guest_v0_trace_stub),
        "ee_trace_guest_store": address(_guest_store_trace_stub),
    }
    rng = random.Random(0x5900)
    vectors = (0, 1, 2, 0x7fffffffffffffff, 0x8000000000000000, 0xfffffffffffffffd,
               0xfffffffffffffffe, 0xffffffffffffffff)
    for opt in (0, 1):
        with OrcSession(imports, opt) as session:
            jit_address = session.resolve(entry, ir, symbol)
            compile_ns = session.last_compile_ns
            assert session.resolve(entry, ir, symbol) == jit_address
            assert session.compile_count == 1
            rejects(lambda: session.resolve(entry, ir + b"\n", symbol), "identity changed")
            rejects(lambda: session.resolve(entry + 1, ir, symbol), "invalid guest entry")
            # Exercise an actual explicit C ABI import, not just a declared
            # but unreachable helper in a null-runtime fixture.
            seen = []
            callback_type = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.c_void_p, ctypes.c_void_p)
            @callback_type
            def probe(cpu, runtime):
                seen.append(cpu)
                return 17

            probe_ir = b"""declare i32 @ee_jit_test_probe(ptr, ptr)
define i32 @guest_import_probe(ptr %cpu, ptr %rt) {
entry:
  %value = call i32 @ee_jit_test_probe(ptr %cpu, ptr %rt)
  ret i32 %value
}
"""
            rejects(lambda: session.resolve(entry + 4, probe_ir, "guest_import_probe"),
                    "unbound EE helper")
            assert session.compile_count == 1
            # A separate session owns the helper binding for this test.
            with OrcSession({"ee_jit_test_probe": address(probe)}, opt) as imported:
                target = imported.resolve(entry + 4, probe_ir, "guest_import_probe")
                assert callback_type(target)(123, None) == 17
                assert seen == [123]
            jit = invoke(jit_address)
            for case in range(128):
                backing_a, a = make_state()
                backing_b, b = make_state()
                # Include boundary values plus deterministic random registers;
                # preserve the entire state, not just scalar destinations.
                for reg in range(1, 32):
                    a.gpr[reg].lo = (vectors[(case + reg) % len(vectors)] if case < 64
                                     else rng.getrandbits(64))
                    a.gpr[reg].hi = rng.getrandbits(64)
                a.pc = entry
                ctypes.memmove(ctypes.addressof(b), ctypes.addressof(a), ctypes.sizeof(a))
                native_reason = native(ctypes.byref(a), None)
                jit_reason = jit(ctypes.byref(b), None)
                assert native_reason == jit_reason == 3, (opt, case)
                assert a.pc == b.pc == 0x00120024, (opt, case)
                assert bytes(a) == bytes(b), (opt, case)
                assert session.resolve(entry, ir, symbol) == jit_address
            assert session.compile_count == 1
            print(f"EE ORC O{opt}: 128/128 exact AOT comparisons; "
                  f"first compile {compile_ns / 1e6:.3f} ms; one cached entry", flush=True)
        rejects(lambda: session.resolve(entry, ir, symbol), "closed")
