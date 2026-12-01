# P5u — deterministic VU1 observation fences and exact multiplication reuse

Experimental only. No production defaults changed.

## Scheduling pilot

`PS2_VU1_DETERMINISTIC_OBSERVATION_JOIN=1` requires VU1 async and excludes
the P5t first-service join. The DMAC nonblocking service returns pending
without querying host readiness. Existing field, ordered MMIO and explicit
join fences still collect the worker. The runner retains first-service
collection when channel 1/2 DMA IRQs, VIF1/GS INTC IRQs, or outstanding PATH3
can observe the staged transfer. VIF1/DMA status reads and additional GIF
and interrupt register observations fence publication. Cancellation and reset
retain the existing discard semantics.

This is an observation-gated experiment, not a console completion timing
model. It deliberately does not invent a clock ratio or delay. Pending DMA
may still affect execution-horizon decisions and HLE direct observations;
worker execution accounts VU cycles only when the job returns and multiple
MSCAL operations may share one staged transaction. No justified predictive
completion deadline exists in the current model. Exact replay can reject
this policy; even an exact retail replay cannot establish console timing.
Guest-cycle submission/publication trace instrumentation remains follow-up.

## Arithmetic

Scalar entries are 16 bytes: ordered raw operands, exact result, overflow,
underflow and valid bit. Capacities 16/64/256 independently target the
authenticated scalar program identity. Only the scalar VU FMAC product
call is redirected; the original helper and all architectural consumers
are unchanged. The vector candidates retain the P5t hash and full key:
a shared noinline wrapper or a packed 51-byte layout. These are independent
of each other; the original 256-entry cache is an additional comparator.

The driver authenticates the four reference input hashes and 55-program
inventory, checks the synchronous raw dispatch and image hashes, preserves
exact A/A/B architectural comparisons, and refuses nonmatching source
inputs. Separate observation A/A and first-service A/A/B groups run for
VU1-only and VU1+GS. Host-only worker counters are retained in receipts
and raw reports; only the named diagnostic fields are excluded from the
cross-policy guest-report comparison. All PAD, image, trace, job count,
pending, and guest architectural checks remain mandatory. Clean timings
and worker attribution runs are separate. The existing source inventory
and EE DLL are reused; no recovery or overwrite-IR is needed.

## Pinned upstream inspection

* PCSX2 [8b37ff47](https://github.com/PCSX2/pcsx2/blob/8b37ff471f8fbe72c3579e1241c8d30778a779ba/pcsx2/MTVU.cpp):
  MTVU records executed VU cycles in four slots and uses their average
  (minimum four) in ExecuteVU to schedule VU_MTVU_BUSY. Vif1_Dma.cpp
  schedules VIF_VU1_FINISH and DMA events. The rolling estimate is not
  suitable as an exact deadline for our deterministic experiment.
* ps2-native-recomp [c9a4212](https://github.com/exoteric33/ps2-native-recomp/blob/c9a4212e85d2a24226828a8386ebc0ce9cf218df/runtime/src/vif.cpp):
  defers some MSCAL launches past subsequent UNPACKs and flushes pending
  VU execution on conflicts. This suggests separating VIF preparation
  from VU execution; it does not establish an exact completion time.
* ps2-web-recomp [d8a0a45](https://github.com/snuri00/ps2-web-recomp/blob/d8a0a452274447b8e1da984bba1a82f7716e3e8f/runtime/src/vif.cpp):
  VIF command interpretation and UNPACK are separate from VU execution.
  Worker publication timing was not established by the inspected file.
* PS2Recomp [ccc1655](https://github.com/ran-j/PS2Recomp/blob/ccc1655f4fe015b1615eb1a5d63e15acf6d69561/ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp):
  VIF MSCAL/MSCALF invoke a VU1 callback; that call site alone does not
  establish scheduling or publication accuracy.

No upstream timing shortcut or arithmetic replacement was ported.

## Remaining work

Per-site recurrence and proven loop-invariant elimination require mapping
emitted FMAC operations to exact guest PCs and accounting for all dynamic
branch, ACC, flag and memory dependencies. Neither is implemented by
this checkpoint. No arithmetic cache or scheduling policy has yet passed
retail performance and exact equivalence gates.

## Site-local reuse and loop audit (P5u-D/E)

The `site-reuse` diagnostic selects one native product call per target (preferring a natural-loop site), with optional `--site ENTRY:HASH:PC:ORDINAL` selectors. It counts exact ordered raw operand matches in the immediately previous call and the previous four calls, including duplicate keys; this is not distinct-key LRU distance. Full CFG edges, including dispatcher edges, are used for dominator-based natural-loop discovery. The receipt retains every recognized site, loop membership and explicit hoist refusal. No arithmetic or guest state is replaced. This is not an all-site dynamic histogram or cost estimate, and no hoisting is admitted without operand/flag/delay-slot invariance proof. A native scalar fixture checks zero keys, ordered keys, exact results, recurrence and a CFG backedge.
