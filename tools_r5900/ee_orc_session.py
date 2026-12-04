"""Isolated EE ORC feasibility harness; not a production runner backend.

Accept only trusted emitter IR and caller-owned C ABI helper addresses.
The caller must keep helper implementations alive until close(), and must
not retain or invoke native addresses beyond the session lifetime.
"""
import hashlib
import re
import time

from llvmlite import binding as llvm


class OrcSession:
    def __init__(self, imports, opt=0):
        if opt not in (0, 1):
            raise ValueError("JIT pilot only admits O0 or O1")
        if any(not re.fullmatch(r"ee_[A-Za-z0-9_]+", name) or
               type(address) is not int or not 0 < address < 2**64
               for name, address in imports.items()):
            raise ValueError("invalid explicit EE helper binding")
        self.imports = dict(imports)
        llvm.initialize_native_target()
        llvm.initialize_native_asmprinter()
        self.triple = llvm.get_default_triple()
        # Match the host C ABI. The jitdefault code model may select ELF on
        # Windows for in-memory JIT linking; this is not the AOT COFF emitter.
        self.machine = llvm.Target.from_triple(self.triple).create_target_machine(opt=opt)
        self.jit = llvm.create_lljit_compiler(self.machine)
        self.entries = {}
        self.trackers = []
        self.compile_count = 0
        self.closed = False

    def resolve(self, pc, ir, symbol):
        if self.closed:
            raise ValueError("JIT session is closed")
        if type(pc) is not int or not 0 < pc <= 0xffffffff or pc & 3:
            raise ValueError("invalid guest entry PC")
        if not isinstance(ir, bytes) or not ir or not re.fullmatch(
                r"(?:ee_fn_[0-9a-fA-F]+|guest_[A-Za-z0-9_]+)", symbol):
            raise ValueError("invalid JIT module input")
        digest = hashlib.sha256(ir).hexdigest()
        if pc in self.entries:
            old_digest, old_symbol, address = self.entries[pc]
            if (old_digest, old_symbol) != (digest, symbol):
                raise ValueError("JIT entry identity changed")
            return address

        started = time.perf_counter_ns()
        with llvm.create_context() as context, llvm.parse_assembly(
                ir.decode("utf-8"), context=context) as module:
            module.verify()
            module.triple = self.triple
            module.data_layout = str(self.machine.target_data)
            definitions = {f.name: f for f in module.functions if not f.is_declaration}
            guest = definitions.get(symbol)
            if guest is None or str(guest.global_value_type) != "i32 (ptr, ptr)":
                raise ValueError("missing or incompatible guest entry ABI")
            # Only the selected guest entry may be externally defined.
            if any(f.name != symbol and f.linkage not in
                   (llvm.Linkage.internal, llvm.Linkage.private)
                   for f in definitions.values()):
                raise ValueError("unexpected external definition")
            if any(g.is_declaration for g in module.global_variables):
                raise ValueError("unbound external global")
            declarations = {f.name for f in module.functions
                            if f.is_declaration and not f.name.startswith("llvm.")}
            used = {operand.name for f in definitions.values()
                    for block in f.blocks for instruction in block.instructions
                    for operand in instruction.operands
                    if operand.name in declarations and
                    operand.value_kind == llvm.ValueKind.function}
            if used - self.imports.keys():
                raise ValueError("unbound EE helper: " + ", ".join(sorted(used - self.imports.keys())))
            builder = llvm.JITLibraryBuilder().add_ir(str(module)).export_symbol(symbol)
            for name in sorted(used):
                builder.import_symbol(name, self.imports[name])
            # No add_current_process(): the pilot does not use process-wide
            # symbol discovery as a substitute for explicit ABI bindings.
            # Use a unique library name even if a failed link is retried.
            self.compile_count += 1
            tracker = builder.link(self.jit, f"ee-{pc:08x}-{self.compile_count}")
        address = tracker[symbol]
        if not address:
            tracker.close()
            raise ValueError("JIT returned a null entry")
        self.trackers.append(tracker)
        self.entries[pc] = (digest, symbol, address)
        self.last_compile_ns = time.perf_counter_ns() - started
        return address

    def close(self):
        if not self.closed:
            self.closed = True
            self.entries.clear()
            for tracker in reversed(self.trackers):
                tracker.close()
            self.trackers.clear()
            self.jit.close()
            self.machine.close()

    def __enter__(self):
        return self

    def __exit__(self, *args):
        self.close()
