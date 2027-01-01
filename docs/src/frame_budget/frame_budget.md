<!-- motech:generated, do not edit by hand -->
[Prev](../decal/decal.md) | [Up](../../Home.md) | [Next](../frame_limit/frame_limit.md)

# frame_budget

The frame budgets of a regression test. A meter is bound in place of the profiler. It adds up what each frame of play sends to the driver, takes its time and holds it to a budget. The marks that feed it exist only in a build with MOTECH_PROFILE at 1, and a test that heard no frame never passes. A result MUST NOT reach a simulation.

- Module: `frame_budget`
- Header: `include/motech/frame_budget.h`
- Source: `src/frame_budget/frame_budget.c`

## Types

- `MoTechFrameMeasure`: Goes on where the counters end, so a counter and a time are both a place in MoTechFrameCost.
- `MoTechFrameCost`: Holds what a frame cost, or as a budget the most that a frame may cost.
- `MoTechFrameMeterConfig`: Names the limit of every measure and two clocks in nanoseconds.
- `MoTechFrameReport`: Holds the frames that were judged, those over the budget, the first of them, the most that one frame took of each measure and the budget itself.
- `MoTechFrameMeter`: Holds the running sums of the open frame and the report of the closed ones.

## Functions

- `motech_frame_budget_unlimited`: Returns MOTECH_FRAME_NO_LIMIT for every measure, so a test sets the ones it holds.
- `motech_frame_budget_over`: Returns one bit for each measure above its limit and 0 for a frame in the budget.
- `motech_frame_measure_name`: Returns the printable name of a counter or a time, and "unknown" for any other number.
- `motech_frame_meter_create`: Copies the budget and the clocks.
- `motech_frame_meter_destroy`: Releases the memory of the meter.
- `motech_frame_meter_api`: Returns the table for motech_profile_bind.
- `motech_frame_meter_play`: A frame begins at the call that enters. What came before it, such as the draws and the pipelines of a loading screen, counts for no frame. Leaving drops the open frame and keeps the report.
- `motech_frame_meter_result`: Writes the report and returns MOTECH_OK when every frame was in the budget.
- `motech_frame_report_text`: Names the frames over the budget, the first of them and the peak and the limit of each measure that was over.

---

## Related

- Module: `frame_budget`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [plugin](../core/plugin.md)
  - [profiler](../core/profiler.md)
  - [text](../core/text.md)
- Used By: none
