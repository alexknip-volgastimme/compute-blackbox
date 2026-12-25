---
name: compute-editor
description: Use for the COMPUTE web editor, UI controls, preset recall, device synchronization, wired or wireless library and browser regressions.
---

# Editor and protocol

Start from [editor events](../../../docs/EDITOR-EVENTS.md), [wireless library](../../../docs/WIRELESS-LIBRARY.md) or [LLP storage](../../../docs/LLP.md) for the interface being changed. Trace the actual browser entry point to its model. Keep the editor independent of individual effects and preserve unknown preset data, revisions and stable coordinates.

Run the selector on the real diff. For editor-only work use `python3 tools/agent_checks.py --paths web/editor.js` to exercise Node and Chromium without building firmware. For a protocol or storage change include the device model. Exercise the gesture and its response, including timeout, concurrent revisions and reconnect where applicable. Report whether the evidence came from Chromium, host firmware or a physical connection.
