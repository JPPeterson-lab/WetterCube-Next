# Changelog

*[Deutsche Version](CHANGELOG.md)* · Module for the [WetterCube Fusion](https://github.com/JPPeterson-lab/WetterCube-Fusion)

## v1.0.2 (2026-12-12)

### New
- **Signed updates:** every firmware now carries a digital WetterCube signature. The Next checks it on every update, over the network and when a file is uploaded in the web interface, before it switches to the new firmware. Unsigned, modified or foreign-signed firmware is rejected (“Die Firmware ist nicht signiert …”). This way nobody can slip in foreign software through the update path.

### Note
- From this version on, older unsigned versions can no longer be installed over the network, only via USB or the web installer.
