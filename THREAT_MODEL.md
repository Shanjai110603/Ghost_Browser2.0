# Ghost Browser — Threat Model

**Version 1.0 | Security Architecture Foundation**

> Every design decision in Ghost Browser is traceable to at least one threat actor
> documented below. Security is an architecture decision, not a bolted-on feature.

---

## 1. Threat Actors

### T1: Website Fingerprinters & Behavioral Ad Trackers

| Attribute | Detail |
|-----------|--------|
| **Description** | JavaScript-based fingerprinting services (FingerprintJS, Google Analytics, Meta Pixel) that build unique device profiles from browser attributes |
| **Capabilities** | Execute JavaScript in page context; read Canvas, WebGL, AudioContext, font lists, navigator properties, screen dimensions, timing APIs |
| **Goals** | Build a persistent cross-site identifier to track the user across websites without cookies |
| **Mitigations** | JSHooks.js canvas noise injection (seeded per-session), WebGL parameter normalization, AudioContext noise, font enumeration blocking, navigator property overrides, screen normalization, performance.now() precision reduction (ISOLATED/TOR), Letterboxer viewport padding |

### T2: Local Network Administrators & Corporate Proxy Observers

| Attribute | Detail |
|-----------|--------|
| **Description** | IT departments, school/workplace network admins, public WiFi operators who inspect traffic at the gateway |
| **Capabilities** | Deep packet inspection of unencrypted traffic, DNS query logging, TLS SNI inspection, installed corporate root CAs for MITM, URL logging via transparent proxies |
| **Goals** | Monitor which websites users visit; enforce content policies; log user behavior |
| **Mitigations** | DNS-over-HTTPS (zero plaintext DNS), Encrypted Client Hello (hides SNI from DPI), TLS 1.3 minimum enforcement (no downgrade), custom CA bundle (Mozilla certdata.txt, not OS store — defeats corporate MITM CAs), Tor bridge/obfs4 support for censored networks |

### T3: ISP-Level Passive Traffic Analysis

| Attribute | Detail |
|-----------|--------|
| **Description** | Internet service providers performing traffic logging, selling browsing data to data brokers, or complying with data retention mandates |
| **Capabilities** | Full visibility into connection metadata (source IP, destination IP, timing, volume), DNS query logs if using ISP resolver, TLS SNI inspection |
| **Goals** | Build browsing profiles for advertising sale; comply with government data retention laws |
| **Mitigations** | DoH/DoT replaces ISP DNS; ECH hides destination domains; Tor mode routes traffic through onion network; WireGuard/SSH tunnel options for custom VPN exits; all connections TLS 1.3+ |

### T4: State-Level Mass Traffic Collection (NSA/GCHQ-Style)

| Attribute | Detail |
|-----------|--------|
| **Description** | Government agencies performing bulk collection of internet traffic at backbone taps and submarine cable junctions |
| **Capabilities** | Passive collection of all traffic metadata at scale, correlation attacks across multiple collection points, quantum computing budget for future cryptanalysis, legal authority for secret court orders |
| **Goals** | Identify communication patterns, build social graphs, correlate anonymous activity with real identities |
| **Mitigations** | Tor mode with per-tab circuit isolation (defeats single-point correlation), ExcludeExitNodes for Five/Nine/Fourteen Eyes countries (configurable), bridge/obfs4 transport to defeat Tor blocking, forward-secret TLS 1.3 cipher suites |

### T5: Active Malware Running on the Same Machine

| Attribute | Detail |
|-----------|--------|
| **Description** | Keyloggers, screen capture malware, clipboard sniffers, browser credential stealers running with user-level or elevated privileges |
| **Capabilities** | Read process memory, monitor clipboard, capture screen, inject DLLs, read files with user permissions, register global keyboard hooks |
| **Goals** | Steal credentials, capture sensitive browsing content, exfiltrate financial data |
| **Mitigations** | AppContainer sandbox for isolated tabs (restricts process capabilities), ClipboardVault (virtual clipboard for ISOLATED/TOR tabs), MemoryCamouflage (CryptProtectMemory for sensitive buffers), disabled DLL preloading in renderer (SetDllDirectory("")), process mitigation policies (dynamic code prohibition, extension point disable) |

### T6: Forensic Disk/Memory Analysis After Session Ends

| Attribute | Detail |
|-----------|--------|
| **Description** | Law enforcement or corporate investigators analyzing the machine's storage and memory after the browsing session has ended |
| **Capabilities** | Full disk analysis tools (EnCase, FTK), RAM dump analysis (Volatility), file carving of deleted data, pagefile/swap analysis, browser profile examination |
| **Goals** | Recover browsing history, cached content, credentials, downloaded files to establish user activity |
| **Mitigations** | RAMDisk for ISOLATED/TOR tabs (never writes to disk), SecureZeroMemory/memset_s on tab close (3-pass wipe), VirtualLock/mlock to prevent swap, Tor data directory on RAMDisk, no history/cookies in ISOLATED/TOR modes, profile secure-delete (DoD 5220.22-M), swap detection advisory |

### T7: Malicious Web Content Attempting Sandbox Escape

| Attribute | Detail |
|-----------|--------|
| **Description** | Exploit kits, drive-by download pages, and browser zero-days embedded in web content targeting the rendering engine |
| **Capabilities** | JavaScript execution in page context, exploitation of WebView2/Chromium vulnerabilities, potential for arbitrary code execution within the renderer process |
| **Goals** | Escape the browser sandbox, execute code on the host system, install persistent malware, access user files |
| **Mitigations** | Multi-process architecture (renderer crash ≠ orchestrator crash), AppContainer with ZERO capabilities (no internet, no filesystem, no registry), process mitigation policies (DEP, ASLR, CFG, CIG, dynamic code prohibition), pixel-streaming in ISOLATED mode (WebView2 never directly visible — even visual exploit chains are contained), seccomp-bpf on Linux (syscall allowlist with KILL_PROCESS for violations) |

### T8: AI Cloud Provider Data Harvesting

| Attribute | Detail |
|-----------|--------|
| **Description** | OpenAI, Anthropic, Google, or other cloud AI providers using sidebar queries as training data or for user profiling |
| **Capabilities** | Receive and store all text sent to their API, correlate queries via API keys and IP addresses, use queries for model training unless explicitly opted out |
| **Goals** | Improve AI models using user data, build advertising profiles, comply with government data requests |
| **Mitigations** | ISOLATED/TOR mode forces local-only AI (never reaches cloud), PIIScrubber strips PII before any cloud request (3-pass: regex → NER → audit), PromptSanitizer prevents web content injection into AI prompts, high-PII-density warning, local inference via llama.cpp in network-isolated sandbox |

---

## 2. Trust Boundary Matrix

| Zone | Trusted | Write Disk | Network Access | Read Clipboard | Spawn Processes |
|------|---------|-----------|----------------|----------------|-----------------|
| **Orchestrator** | Yes | Profile dir only | No | Yes (main only) | Yes |
| **RendererWorker** | Partial | No | No (via proxy only) | No | No |
| **IsolatedTab** | No | No (RAMDisk only) | No (via proxy only) | No (vault only) | No |
| **NetworkEngine** | Partial | No | Yes (controlled) | No | No |
| **TorProcess** | No | RAMDisk only | Yes (Tor network only) | No | No |
| **AIWorker** | Partial | No | No (local) / Controlled (cloud) | No | No |
| **UserProfile** | Yes | Profile dir | No | No | No |
| **OS Kernel** | Yes | Yes | Yes | Yes | Yes |

### Trust Boundary Transitions

- **Orchestrator → Renderer**: IPC channel with session-token authentication. All messages typed and validated.
- **Renderer → Network**: No direct network access. All requests proxied through NetworkEngine via localhost.
- **Orchestrator → AI**: IPC channel. Cloud requests always pass through PIIScrubber first.
- **IsolatedTab → OS Clipboard**: Virtual clipboard vault. OS clipboard only accessible with explicit user confirmation dialog.

---

## 3. Attack Surface Analysis

### 3.1 URL Bar Input

| Attribute | Detail |
|-----------|--------|
| **Vector** | User types or pastes a URL; crafted URLs may exploit URL parsers or trigger unintended navigation |
| **Impact** | Navigation to malicious content, javascript: URI execution, data: URI exploitation |
| **Mitigation** | URL sanitization in orchestrator before forwarding to renderer; block javascript: and data: URIs in address bar input; blocklist check before navigation; HTTPS enforcement in ISOLATED/TOR modes |

### 3.2 Downloaded Files

| Attribute | Detail |
|-----------|--------|
| **Vector** | Files downloaded from the web may contain malware, exploits, or tracking metadata |
| **Impact** | Malware execution, sandbox escape via file handler exploits, de-anonymization via embedded metadata |
| **Mitigation** | All downloads intercepted — never reach disk directly; magic byte MIME detection (don't trust Content-Type); staged in RAMDisk for ISOLATED/TOR modes; SHA256 hash displayed; virus scan integration; Tor mode warns about file metadata de-anonymization |

### 3.3 AI Sidebar Input

| Attribute | Detail |
|-----------|--------|
| **Vector** | Web page content passed to AI may contain prompt injection attacks; user queries may contain PII |
| **Impact** | AI model manipulation, PII leakage to cloud providers, unintended disclosure of browsing content |
| **Mitigation** | PromptSanitizer wraps web content in hard delimiters with anti-injection system prompt; PIIScrubber strips PII from cloud requests; ISOLATED/TOR forces local-only inference; injection pattern detection and stripping |

### 3.4 WebView JavaScript Execution

| Attribute | Detail |
|-----------|--------|
| **Vector** | Arbitrary JavaScript runs in the renderer process; exploits may target Chromium/V8 vulnerabilities |
| **Impact** | Renderer process compromise, sandbox escape, information disclosure |
| **Mitigation** | Process isolation (renderer is separate .exe); AppContainer with zero capabilities; process mitigation policies; JSHooks.js runs before page scripts with non-reversible property overrides; WebView2 keeps its own security updates via Evergreen runtime |

### 3.5 IPC Messages Between Processes

| Attribute | Detail |
|-----------|--------|
| **Vector** | A compromised child process may send forged IPC messages to the orchestrator to gain elevated privileges |
| **Impact** | Privilege escalation, navigation hijacking, data exfiltration via crafted messages |
| **Mitigation** | HMAC-SHA256 session tokens on every message; magic byte validation; payload size limit (10MB); message type validation; 5-consecutive-reject kill policy; Named Pipe DACL restricts to current user SID only; all messages are strongly-typed C++ structs (not JSON strings) |

### 3.6 Profile Import

| Attribute | Detail |
|-----------|--------|
| **Vector** | Importing bookmarks, history, or credentials from other browsers may introduce malicious content |
| **Impact** | XSS via malicious bookmark URLs, credential injection, history poisoning |
| **Mitigation** | All imported URLs sanitized; bookmark titles HTML-escaped; imported credentials re-encrypted with Ghost vault key; import preview shown before applying |

### 3.7 Custom Bridge Configuration

| Attribute | Detail |
|-----------|--------|
| **Vector** | User-provided Tor bridge addresses may be malicious relay operators performing traffic analysis |
| **Impact** | Traffic correlation, de-anonymization of Tor users |
| **Mitigation** | User warning that custom bridges should be from trusted sources; bridge addresses are not persisted in ISOLATED mode; obfs4 transport support to defeat bridge probing |

---

## 4. Accepted Risks

### Explicitly Out of Scope

| Risk | Reason |
|------|--------|
| **Cold-boot RAM attacks** | Requires physical access and specialized hardware. Mitigation would require encrypted RAM (hardware feature not controllable by software). VirtualLock/mlock reduces but does not eliminate this risk. |
| **Malicious USB/DMA attacks** | Physical DMA attacks (Thunderbolt, FireWire) can bypass all software protections. This is a hardware/firmware security concern outside the browser's control. |
| **Malicious OS-level drivers/rootkits** | A kernel-level rootkit has complete control over the system. No userspace application can defend against a compromised kernel. Users must maintain OS integrity. |
| **Legal compulsion of the user** | Legal orders compelling the user to decrypt data or reveal passwords are outside the technical threat model. The browser provides technical protections, not legal ones. |
| **Tor global passive adversary** | A hypothetical adversary who can observe all Tor entry and exit traffic simultaneously could perform end-to-end correlation. This is a known limitation of Tor's design, not a Ghost Browser deficiency. Per-tab circuit isolation and exit node country exclusion provide partial mitigation. |
| **Side-channel CPU attacks** | Spectre/Meltdown variants may allow cross-process information leakage. WebView2's site isolation and OS micrcode patches provide the primary defense. |
| **Supply chain attacks on dependencies** | A compromised vcpkg package could introduce backdoors. Mitigation: pinned versions, build reproducibility, and manual review of dependency updates. |

---

*This document is a living artifact. Update whenever the architecture changes or new threat vectors are identified.*
