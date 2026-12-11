# KODA YASMIN runtime (compositional)

Reusable C++20 ROS 2/YASMIN library implementing KODA `IOperation` and its
compositional controls.

- `operation.h`, `lifecycle_types.h`: KODA lifecycle and completion contract.
- `lifecycle_state.h`: single bridge from an operation to `yasmin::State`.
- `data_binding.h`, `bound_operation.h`: typed flow/capability data bindings.
- `composite_operations.h`: sequence, choice, named-flow, repeat, retry, within,
  terminal constructs. All child arguments are `OperationPtr`.

The runtime depends on `yasmin`, not `yasmin_ros`. ROS action/service/topic
clients belong to separate generated capability owners implementing
`IOperation`.

Refer to `../README_COMPOSITIONAL.md` for migration, testing and known semantic
limitations (especially macrostep conformance).

## KODA message events (iteration 3)

`message_event_bus.h` provides a per-mission, thread-safe event bus keyed by
resolved `(capability receiver symbol, emitted event symbol)`. The generated
capability owner publishes immutable payload snapshots to this bus.
`message_handler_operation.h` translates KODA's interrupting and
non-interrupting message handlers into compositional `IOperation` wrappers.
See `../README_MESSAGE_EVENTS.md` for the generated registry interface.
