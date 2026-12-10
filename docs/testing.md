# Verification and demonstration

## Reproduce the software checks

With the [Windows prerequisites](setup.md) in place, install Playwright Core in a local test tool directory. Use an existing compatible Chromium-based browser executable. The test starts an isolated broker and Node-RED with independent credentials, ports and SQLite storage.

```powershell
npm install --prefix .\.test-tools playwright-core
.\tests\Run-Integration.ps1 -PlaywrightModule .\.test-tools\node_modules\playwright-core
```

The default browser path is Chrome. For another browser pass its actual path with `-BrowserExecutable`. Test output is written to a dedicated run directory in the local runtime and the script prints its location.

The [recorded integration results](../tests/exhibition-results.json) cover topic validation, stale readings, access control, controls, alert ordering, browser audio controls and persistence after a Node-RED restart. The recorded timings are from synthetic software messages. The isolated integration test uses synthetic vital signs and gas states.

## Demonstrate on the prototype

1. Power up with the bed empty and open the dashboard. Check **Live** and the bedside TFT.
2. Press **Nurse Call**. Check the green LED and the alert in Nurse Station. Acknowledge it to silence repeat audio, then clear the call and verify that the active call resolves.
3. Place a suitable demonstration load on the model bed and wait for **Occupied**. Remove it and observe **Bed Exit**. Return the load to clear the condition.
4. Toggle the room light. Trigger PIR and verify corridor lighting in **Auto**. Try manual corridor activation and return to **Auto**. Try manual ventilation and then return to **Auto**.
5. Verify the surface temperature and relative sound cards. Use the optical sensor in a consenting test with no personal readings recorded for distribution.
6. Turn on browser alert sound and use **Test alarm**. The TFT shows local warnings independently.

## Documented results and limits

- The ESP32 firmware was built and uploaded. The board reported fresh local MQTT telemetry for room climate, bed state, surface temperature and noise. The TFT displayed the expected patient view, with optical readings on contact. The optical FIFO recovery was observed after brief streaming gaps.
- The physical nurse input, bed transitions and PIR appeared in hardware telemetry. Room light, corridor and fan commands returned device acknowledgements. These confirm reported output states. Visually verify each actuator in your own setup.
- The published flow preserved the prototype's existing SQLite records during migration. The isolated restart test verified persistence for events, alerts and sampled trends.
- The laptop dashboard showed **Live** in Brave. The adjusted Standard alarm measured about 3.1 seconds for high priority and 4.2 seconds for emergency in Web Audio. The speaker level depends on local settings.
- A controlled end-to-end Windows shutdown and restart test and a separate Wi-Fi disconnection test remain pending. High gas was exercised with synthetic inputs in the isolated tests.
