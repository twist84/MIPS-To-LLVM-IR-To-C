"""Isolated, LLVM-proven EE execution pipelines; no new alias promises."""
import hashlib

PIPELINES = {
    "residency": ("post_order_function_attributes", "always_inliner",
                  "argument_promotion", "sroa", "instruction_combine", "new_gvn"),
    "state-memory": ("new_gvn", "dead_store_elimination", "mem_copy_opt",
                     "instruction_combine"),
    "block-chain": ("jump_threading", "simplify_cfg", "instruction_combine"),
}
PIPELINES["execution-combined"] = tuple(
    name for mode in ("residency", "state-memory", "block-chain")
    for name in PIPELINES[mode])
MODES = tuple(PIPELINES)


def run_pipeline(module, machine, mode):
    import llvmlite.binding as llvm
    # Respect all existing linkage, observer calls, memory effects and
    # terminators. In particular, CFG threading is intra-function only:
    # no native dispatch return is replaced by a guest-function call.
    def public():
        return sorted((fn.name, str(fn.global_value_type)) for fn in module.functions
                      if not fn.is_declaration and fn.linkage == llvm.Linkage.external)
    before = public()
    with llvm.create_pipeline_tuning_options(2) as tuning:
        with llvm.create_pass_builder(machine, tuning) as builder:
            with llvm.create_new_module_pass_manager() as passes:
                for name in PIPELINES[mode]:
                    getattr(passes, "add_" + name + "_pass")()
                passes.run(module, builder)
    module.verify()
    if public() != before:
        raise ValueError("EE execution pipeline changed public function inventory")
    return hashlib.sha256(str(module).encode("utf-8")).hexdigest()
