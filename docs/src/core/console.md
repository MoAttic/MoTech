<!-- motech:generated, do not edit by hand -->
[Prev](conformance_toy.md) | [Up](../../Home.md) | [Next](cvar.md)

# console

The command console: dispatcher, log ring, history, line editor and input capture. The index of a log or history line MUST be below its count.

- Module: `core`
- Header: `include/motech/console.h`
- Source: `src/core/console.c`

## Types

- `MoTechConsoleDeferFn`: Returns 1 to run the statement now, MOTECH_OK when it kept the statement for the next tick and a negative status to refuse it.

## Functions

- `motech_console_create`: Returns a console over the cvar registry that runs command lines, or nullptr on failure.
- `motech_console_destroy`: Frees the console, its log and its history.
- `motech_console_set_output`: Sends every printed line to the callback.
- `motech_console_set_reader`: Lets the exec command load scripts through the callback.
- `motech_console_print`: Records the line and forwards it to the sink. The text may be one of the console's own log lines.
- `motech_console_log`: Records the line without calling the sink.
- `motech_console_register`: Adds the command with its callback and help text.
- `motech_console_mark_simulation`: Makes every later run of the command ask the deferral first.
- `motech_console_set_deferral`: Hands the statement of a marked command to the callback before it runs.
- `motech_console_unregister`: Drops the command of the name.
- `motech_console_has_command`: Returns true when the command is registered.
- `motech_console_help`: Returns the help text of the command.
- `motech_console_command_count`: Returns the number of registered commands.
- `motech_console_is_complete`: Returns true when every built in command is registered.
- `motech_console_exec`: Returns the first failure status, or MOTECH_OK.
- `motech_console_log_count`: Returns the number of kept log lines.
- `motech_console_log_line`: Returns the log line at the index, where index 0 is the oldest kept line.
- `motech_console_log_clear`: Drops every log line.
- `motech_console_history_count`: Returns the number of kept submitted lines.
- `motech_console_history_line`: Returns the submitted line at the index, where index 0 is the oldest kept line.
- `motech_console_is_open`: Returns true while the console is open.
- `motech_console_set_open`: Sets the open state.
- `motech_console_toggle`: Opens a closed console and closes an open one.
- `motech_console_set_toggle_source`: Selects the input source that toggles the console.
- `motech_console_handle_input`: Decides whether the console consumes an input event.
- `motech_console_input_text`: Appends text to the pending line.
- `motech_console_input_backspace`: Removes the last character of the pending line.
- `motech_console_input_line`: Returns the text typed so far.
- `motech_console_submit`: Submits the pending line.

---

## Related

- Module: `core`
- Uses:
  - [safety](../../include/motech/safety.md)
  - [status](../../include/motech/status.md)
  - [cvar](cvar.md)
  - [text](text.md)
  - [input](../input/input.md)
- Used By:
  - [config](config.md)
  - [engine](engine.md)
