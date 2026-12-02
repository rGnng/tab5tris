# tab5tris

Planning and hardware research for a low-latency block-stacking game on the M5Stack Tab5. Apotris by akouzoukos is the reference for gameplay controls and timing. The Tab5 version will use its own font, graphics, and tablet layout.

The first hardware milestone is a USB-A controller diagnostics app that measures incoming gamepad reports and reads controller battery status when the device exposes it. The same milestone will establish the Tab5 panel's actual refresh rate and measure input-to-display latency before choosing a rendering path.

- [Implementation plan and hardware acceptance tests](PLAN.md)
- [Apotris upstream](https://gitea.com/akouzoukos/apotris)
- [M5Stack Tab5 hardware documentation](https://docs.m5stack.com/en/core/Tab5)

Project material is licensed under [GNU AGPL v3.0](LICENSE.txt), matching the upstream license version. See the plan for attribution, dependencies, and firmware source distribution.
