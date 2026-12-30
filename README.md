# athrill-target-xtensa

The Xtensa target of [Athrill](https://github.com/toppers/athrill). Its first chip is to be the ESP32-S3, which has two Xtensa LX7 cores.

**There is no code here yet, and nothing runs.** The plan, its stages and what counts as done are in [the first issue](https://github.com/hakoniwalab/athrill-target-xtensa/issues/1).

The goal is to start the official [AtomVM](https://github.com/atomvm/AtomVM) image for the ESP32-S3 unmodified, together with a robot in a simulation, and to save and restore both at any moment.

- **Here:** the processor, the start of a program from the mask ROM and the flash image, and their tests.
- **In [athrill-device](https://github.com/hakoniwalab/athrill-device):** the peripherals, such as UART and timers.
- **Other ESP32 chips:** the ESP32-C3 has a RISC-V processor and belongs to [athrill-target-riscv](https://github.com/hakoniwalab/athrill-target-riscv).

ESP32 and Espressif are trademarks of Espressif Systems, Xtensa is a trademark of Cadence Design Systems. This project is not connected with them.

## License

[MIT](LICENSE)
