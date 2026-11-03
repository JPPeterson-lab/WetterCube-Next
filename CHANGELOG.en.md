# Changelog

*[Deutsche Version](CHANGELOG.md)* · Module for the [WetterCube Fusion](https://github.com/JPPeterson-lab/WetterCube-Fusion)

## v1.0.1 (2026-12-01)

### Fixed
- **Automatic search for the Fusion:** without a fixed address the Next took the first WetterCube on the network, even a WetterCube Node, and then got no data. It now only looks for devices that provide data for the Next (Fusion and Apex), with a Fusion taking priority.
