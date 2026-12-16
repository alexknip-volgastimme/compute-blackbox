import {readFirmwareInfo,installedLabel,firmwareDetails} from "./firmware-info.js?v=identity-1";
import {bindTelemetryPreference} from "./telemetry.js?v=installation-statistics-02";
import { orderedModules } from "./module-library.js?v=nam-4";
import { dumpNor, bluetoothDiagnostic, hardwareDspDiagnostic, upload, effectCapabilities, installedEffects, removeEffect, activateEffect } from "./llfx.js?v=nam-4";
import {formatHardwareDsp} from "./hardware-dsp-report.js?v=hwdsp-1";
import {formatBluetoothReport} from "./bluetooth-report.js?v=identity-1";
import {startCopilot} from "./copilot.js?v=letters-1";
import { startEditor } from "./editor.js?v=nam-4";
