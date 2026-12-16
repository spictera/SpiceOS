# Security Policy

## Security Philosophy

Security is at the very core of **SpiceOS**. Built on RISC-V with **CHERI** (Capability Hardware Enhanced RISC Instructions) and governed by **CHARLITA**, SpiceOS enforces pure capability-based security where programs start with zero ambient authority.

Because our primary mission is eliminating memory-safety vulnerabilities and unauthorized privilege escalation, we take all potential security bugs—especially capability leaks, sandbox escapes, and kernel traps—very seriously.

## Supported Versions

SpiceOS is currently in active development. Security fixes are applied directly to the `main` branch.

| Version / Branch | Supported          |
| ---------------- | ------------------ |
| `main`           | :white_check_mark: |
| Older commits    | :x:                |

## Reporting a Vulnerability

**Please do not report security vulnerabilities through public GitHub Issues, Discussions, or Pull Requests.**

If you discover a security vulnerability, capability bypass, or memory-safety issue in SpiceOS, please report it privately so we can address it before public disclosure:

1. **GitHub Private Vulnerability Reporting:** Use the **"Report a vulnerability"** button under the **Security** tab in this repository (if enabled).
2. **Email:** Send a detailed report to **info@spictera.com** with the subject line `[SECURITY] SpiceOS Vulnerability Report`.

### What to Include in Your Report

To help us reproduce and resolve the issue quickly, please include:
* A clear description of the vulnerability and its potential impact (e.g., capability forgery, out-of-bounds memory access, SpiceFS permission bypass).
* The affected subsystem (**CHARLITA**, **DESIRÉE**, **ANNICA**, **SpiceFS**, system libraries, etc.).
* Step-by-step instructions or a minimal proof-of-concept (PoC) to reproduce the issue in QEMU or on hardware.
* Relevant trap logs, register dumps, or build configuration details.

## Response & Disclosure Process

* **Acknowledgment:** We aim to acknowledge receipt of your vulnerability report within **48–72 hours**.
* **Assessment & Fix:** We will investigate the issue, keep you updated on our progress, and work on a patch in a private branch.
* **Disclosure:** Once a fix is merged into `main`, we will publish a security advisory and credit you for the discovery (unless you prefer to remain anonymous).
