"""Experimental alias attributes for the private ABI-v20 VU1 native call.

Only private, disjoint state storage and distinct output counters receive
noalias. DATA can be reached through the XGKICK context, so neither DATA
nor the context or function pointers may be marked noalias.
"""
import re

from vu1_flag_local import ABI_ARGS

PRIVATE = ("vi", "i", "tpc", "vf", "q", "mac", "status", "cycles_out",
           "last_pc_out", "acc", "clip", "p", "r", "acc_overflow")
ABI_CONTRACT_REVISION = "560e0a7cd6209d5289c46daae314f7b46e913bcc"


def transform(source):
    source = source.replace("\r\n", "\n")
    pattern = (r"(?m)^define dso_local (?:hidden |dllexport )?i32 "
               r"@ee_vu1_program(?:_\d+)?\(" + re.escape(ABI_ARGS) + r"\) \{\nentry:\n")
    matches = list(re.finditer(pattern, source))
    if len(matches) != 1:
        raise ValueError("unexpected private VU1 ABI or pre-existing attributes")
    match = matches[0]
    args = ABI_ARGS.split(", ")
    annotated = [arg.replace("ptr %", "ptr noalias %", 1)
                 if arg.startswith("ptr %") and arg[5:] in PRIVATE else arg
                 for arg in args]
    if sum("noalias" in arg for arg in annotated) != len(PRIVATE):
        raise ValueError("private VU1 ABI attribute inventory differs")
    new_header = match.group().replace(ABI_ARGS, ", ".join(annotated), 1)
    return source[:match.start()] + new_header + source[match.end():], {
        "private_noalias": list(PRIVATE),
        "unannotated_shared_or_callback": ["data", "kick", "kick_context", "efu"],
        "runtime_contract_revision": ABI_CONTRACT_REVISION,
    }
