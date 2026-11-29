# Unity / Syndicate — independent velocity research

Experimental read-only probe. Existing TXAA-dependent add-ons remain on main. Do not install them alongside this probe during capture.

Install AnvilShaderProbe.addon64 with ReShade 6.8 full add-on support beside ACS.exe or ACU.exe. Start with Syndicate, AA off (or FXAA if no off option). Capture stationary, camera rotation, running/traversal, NPC motion with fixed camera, carriages/horses, then TXAA on as comparison. Select one phase in Anvil Shader Probe overlay, close overlay and play 10–15 seconds, repeat; Stop and save. Also capture AA off phase before switching to TXAA. Zip %LOCALAPPDATA%\\AnvilShaderProbe\\ACS and send it. For Unity use ACU folder.

All DXBC shaders created during session are dumped as CSO and ASM. phase_counts.csv counts binds; bindings.csv records descriptor changes; draw_bindings.csv records unique actual PS/CS inputs and outputs, resource IDs, VS and context type, capped at 60,000 signatures. Native binding queries and disk IO can reduce performance; this is a diagnostic, not a benchmark. No game shader replacement, no readback, no AA requirement. Indirect draws are not captured by draw snapshots yet.

Future renderer: Vector Motion Blur, fixed 32 samples, motion blur intensity, maximum blur length, optional rejection only where suitable. Do not assume a valid independent velocity producer exists until capture proves it.

## v0.2 targeted probe
Default capture tracks known native motion-related shader hashes and shaders with reflected motion/velocity texture names. The full producer/consumer checkbox restores general binding snapshots; enable it for a short AA-off camera rotation and NPC/vehicle test. Indirect draws are also recorded. target_draws.csv counts actual draw callbacks, velocity_candidates.csv records reflected names and slots. Output is %LOCALAPPDATA%\\AnvilShaderProbe-v0.2\\ACS (or ACU). No live velocity visualization or GPU readback yet; binding evidence alone cannot establish pixel contents. Build and runtime validation pending.

## v0.3 camera target capture
Tracks PS 01FF6051/C4DCA4EC/D263AFB1, discovers their single-sample R10G10B10A2 target and records subsequent readers/writers in velocity_edges.csv (draw recording order, not guaranteed execution order). Select each phase, move in game, and request a pixel snapshot using the overlay button. The next matching-device present copies the target to staging and saves raw packed RG10 plus a decoded PPM preview and dimensions. May stall briefly; present-time content can have been overwritten or reused. No live overlay preview. Output: %LOCALAPPDATA%\\AnvilShaderProbe-v0.3\\ACS. Preserve raw data; camera shader encoding is negative signed square root plus 0.5. Compile/runtime unverified.
