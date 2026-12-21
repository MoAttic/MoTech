# MoTech

MoTech is a small, modular ISO C23 engine library. The engine knows nothing about any game. Every game and every mod is a plugin behind a versioned C ABI.

## Guide

- [Architecture](Architecture) describes the modules, the boot path and the pack layout.
- [PluginAbi](PluginAbi) defines plugin kinds, ABI versions and the GameMod host table.
- [C23SafetyAndTesting](C23SafetyAndTesting) lists the compiler flags, sanitizers, lint and test rules.
- [GameModConformance](GameModConformance) explains how a GameMod proves compliance.
- [DocumentationMeta](DocumentationMeta) defines how to write and maintain these pages.
