# Extensions Architecture â€” Deferred to v2.0

The Ghost Browser v1.0 does not include an extension system.
WebView2 extension support is explicitly disabled in settings.

## Planned v2.0 Architecture

- Manifest V3-compatible extension loading
- Per-extension sandbox (separate process)
- Content script injection via JSInjector pipeline
- Extension permissions mapped to AppContainer capabilities
- Extension storage encrypted per-profile

## Security Considerations

- Extensions must be signed by a trusted publisher
- No access to IPC channels (extensions cannot communicate with child processes)
- No access to ISOLATED/TOR tab content
- Network requests from extensions go through BlocklistEngine