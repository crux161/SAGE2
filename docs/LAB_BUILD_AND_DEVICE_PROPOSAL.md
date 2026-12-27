# SAGE·Lab project builds and virtual devices

**[Roadmap LAB.12 and LAB.13](ROADMAP.md#adopted-proposals) · user projects only · editor and CLI shared services**

A developer selects **NOISE COMPLAINT → Linux ARM64 → Test device → Run**. Lab builds the selected target, starts a disposable machine, deploys the exact build, streams the application log and displays its exit status. Changing the device to a native runner reuses a compatible artifact. Changing from CMake to Bazel leaves the device profile alone.

Keep three decisions independent. The **build provider** turns a target into a runnable bundle. The **device provider** manages a machine. The **guest runner** installs and starts one application inside that machine. Put orchestration in a host tool shared by Lab and `sage2_cli`. Keep Qt widgets, VM controls and build tools out of game runtimes. SAGE2's own CMake build stays as it is.

## 1. Where Bazel earns its place

**Offer Bazel for projects that already use it**, particularly those coordinating native libraries, generated data, tools and several target platforms. A team with a working Bazel graph should be able to select a label in Lab and reuse its toolchains and cache. A small C# game gains little from maintaining a second build graph. Keep its one-click SDK path. A native launcher with a conventional CMake build is a useful second fixture.

[Project schema v1](PROJECTS.md) currently records a solution, C# project and assembly. The [shared project code](../editor/project/project.cpp) constructs `dotnet build` or `dotnet publish`. The [CLI](../tools/cli/main.cpp) requires a .NET path for build, while [Lab](../editor/sagelab/project_session.cpp) stages a managed output directory for Play. The existing boundary to extract is the command and output contract. Replacing the top-level engine generator would leave these assumptions untouched.

**When to choose it.** Keep CMake for a self-contained native game whose dependencies already ship CMake targets. Trial Bazel when one edit currently rebuilds unrelated products, when a team shares build outputs across CI and workstations, or when a monorepo already exposes the game as a label. For a new project, benchmark the same clean build, no-op build, single gameplay edit and clean CI rebuild with a warm cache. Record setup time and maintenance of dependencies as well as elapsed time. If packaging or shader cooking dominates, improve those stages first. No engine toolchain migration follows from a user choosing Bazel.

### Proposed project contract

Keep v1 behavior unchanged when there is no optional `Build/targets.json`. Make that file the first opt-in extension for a SAGE2 project. A future manifest revision could support native-only projects without a placeholder solution once loading, diagnostics and template policy are settled. File paths are project-relative. Tool locations, acceleration preferences, installed guest images and credentials stay in the user's local configuration.

```json
{
  "schemaVersion": 1,
  "targets": [
    {
      "id": "scripts",
      "provider": "dotnet",
      "product": "script-library"
    },
    {
      "id": "race-linux",
      "provider": "bazel",
      "label": "//game:linux_bundle",
      "profile": "linux_arm64",
      "rid": "linux-arm64",
      "product": "application"
    }
  ]
}
```

The example assumes the game already defines that label and profile. A runtime identifier describes the required output. Selecting it does not install a cross-compiler or turn a macOS build into a Linux binary. If the local provider cannot produce that target, route the request to a configured Linux builder or explain the missing toolchain. A project can package a managed artifact made by a previous stage. Give each stage one owner to avoid building scripts twice.

| Interface | Required behavior |
| --- | --- |
| Discover and plan | Report supported products, host and target pairs, debug symbols, tests and reload capabilities. Return a structured plan with executable, argv, working directory, allowed environment and expected outputs. No implicit provider choice when several manifests exist. |
| Build, test and cancel | Consume target, configuration, SDK identity and input revision. Stream typed progress and file diagnostics with raw output as fallback. Return invocation ID and exit status. Cancel only this invocation and discard its staging directory. Preserve the last good artifact. |
| Collect | Return a versioned manifest with product kind, target OS/ISA/RID, engine ABI, entry point, files with sizes and digests, dependencies, runfiles, symbols and source mappings. Package the engine runtime and native dependencies needed by the target. Require the project to supply the bundle recipe before M11.6 export exists. |
| Consume | Verify every path and digest against the staged bundle. Reject escaping links, missing dependencies, wrong ABI and stale invocation IDs. Atomically promote successful results. Only the managed script product may enter the current reload path. An application bundle goes to a runner. |

**Provider details**

- **.NET first.** Preserve locked packages, generated project metadata, analyzers, CoreCLR Play and Native AOT output. Existing `sage2_cli build PROJECT --dotnet DOTNET` remains valid. Keep the metadata refresh before compilation and retain previous scripts on failure.
- **CMake adapter.** Use a project-supplied configure and build preset, explicit target and configuration. Read target artifacts from the [CMake File API codemodel](https://cmake.org/cmake/help/latest/manual/cmake-file-api.7.html). Use a project-owned staging or install rule for content and shared libraries. An executable alone is insufficient.
- **Bazel adapter.** Respect the project's pinned Bazel version and [module configuration](https://bazel.build/external/overview). For the example, invoke `bazel build //game:linux_bundle --config=linux_arm64 --build_event_json_file=<invocation-file>` with separate arguments. Associate completion with the requested configured target. Follow named file sets to its declared bundle manifest and outputs using the [Build Event Protocol](https://bazel.build/remote/bep) and [output examples](https://bazel.build/remote/bep-examples). Require materialized local outputs before staging. Do not guess a path under `bazel-bin`, scrape console text or shut down a shared Bazel server on cancellation.
- **Other tools later.** A host-side subprocess can implement the same versioned request and event schema. Add a provider when a real project supplies a fixture. Do not embed a scripting shell in the project manifest.

Project builds and even discovery commands can execute project code. Extend Lab's existing trust prompt to cover the selected provider and configuration. Opening an untrusted project only reads static metadata. Treat a changed executable or new provider as a changed trust decision. A guest VM isolates the running target while the host build still has the host user's permissions.

## 2. Virtual devices as execution targets

Use the device-management interaction of virt-manager. List installed devices with image revision, guest architecture, RAM, vCPUs, graphics, acceleration and readiness. Support create from profile, start, stop, cold reset, run again and remove the disposable instance. Show serial console, application log, exit code and a separate display when available. The project requests capabilities. The developer chooses an installed device that meets them.

| Provider | Intended use | Boundaries |
| --- | --- | --- |
| Native process | Establish the build and runner contract on the developer's machine. | No VM overhead. Exercise the same artifact checks and result reporting. |
| Direct QEMU | First local VM on macOS arm64. Start with ARM64 Linux on HVF and a TCG fallback. Also suitable for explicitly selected cross-architecture checks. | Lab owns one child. Use a dedicated [QMP](https://www.qemu.org/docs/master/interop/qmp-spec.html) channel with greeting, capabilities, request IDs and asynchronous events. Keep serial logs separate. |
| libvirt QEMU | Preferred Linux management option for existing fleets and persistent profiles. Start with per-user `qemu:///session` when available, then qualified KVM hosts. | Use the [libvirt QEMU driver](https://libvirt.org/drvqemu.html) and [domain lifecycle API](https://libvirt.org/html/libvirt-libvirt-domain.html). Never compete with libvirt for control of the same QEMU process. Default to transient Lab-owned domains. |
| crosvm | Compare a purpose-built Linux/KVM appliance using a pinned kernel, root image and VirtIO devices after the first guest works. | Use the [crosvm control socket and disk options](https://crosvm.dev/book/running_crosvm/advanced_usage.html). Probe supported devices and lifecycle actions. Adopt it for a profile only if deployment and logs work and measured startup or resource use improves. |
| Icicle research | Study [Icicle's emulator](https://github.com/icicle-emu/icicle/blob/4f553f272bd9bd03879d00d415c5cd28b605ffdb/README.md) and [component split](https://github.com/icicle-emu/icicle/blob/4f553f272bd9bd03879d00d415c5cd28b605ffdb/.gitmodules) for a future small device or firmware model. | Requires a specific board, peripheral model and test workload. A desktop application needs a guest OS, process services and graphics. The full-system providers cover that initial requirement. |

### First device profile

Start with one approved, redistributable or developer-supplied Linux ARM64 image, 2 vCPUs, 2 GiB RAM, a compatible boot path and a preinstalled small runner. Use a read-only base and a unique writable overlay per launch. Keep the project tree and host credentials unmounted. Record image digest, firmware, accelerator and tool versions in every result. Use an isolated channel for deployment and no guest network by default. Unsupported combinations report the missing capability before launch.

**Separate control from application execution.** QMP or libvirt controls machine state. A guest service reports its own version, OS/ISA, supported bundle kinds, storage and graphics capabilities. Start with a named virtio-serial port under QEMU and a length-delimited protocol. A crosvm provider may map that same protocol to vsock. The [QEMU guest agent](https://www.qemu.org/docs/master/interop/qemu-ga.html) is an optional guest-management facility. A dedicated application runner keeps the deployment contract common to both VMMs.

1. **Plan.** Match target and guest OS, ISA, runtime dependencies and product. Require a compatible display and Vulkan profile only for graphical applications. Keep separate IDs for build, VM and application run.
2. **Boot.** Launch from the disposable overlay. Wait for the control channel, then require a guest handshake within a configured timeout. Distinguish a running VM from a ready guest. Retain serial logs for boot failures.
3. **Deploy.** Transfer the manifest and missing content in bounded chunks to a guest staging directory. Verify contents and permissions before atomic promotion. Accept only bundle-relative paths and the declared entry point. Never expose a general host execution channel.
4. **Run.** Launch as an unprivileged guest account. Stream stdout, stderr, structured events and exit status. Preserve the difference between a game crash, lost agent, cancelled run and hypervisor failure. Map source paths for later LAB.9/10 debugging. A display console or remote desktop is independent of logs and process control.
5. **Reset.** Request application shutdown, then guest shutdown. On timeout terminate only the owned instance. Save requested diagnostics, release channels and remove its disposable overlay. Enable snapshots only after guest identity, open sockets and clocks can be reset safely.

**Graphics is an independent gate.** A virtual framebuffer or a working desktop does not establish Vulkan 1.3 feature support. Begin with a headless application such as the [NOISE COMPLAINT referee](../projects/NoiseComplaint/ROADMAP.md). Next probe a guest software ICD or qualified accelerated device using the actual SAGE2 feature list. Capture a SAGE2 frame and exercise input and presentation. A separate [server render worker](HEADLESS_RENDER_WORKERS_PROPOSAL.md) cannot certify guest graphics or interactive latency.

### Local feasibility check

On this macOS arm64 workstation, QEMU 11.1.4 accepted the following probe. A second run used `-accel tcg -cpu max`. Both returned a QMP greeting, acknowledged `qmp_capabilities`, reported `prelaunch` and one CPU through `query-status` and `query-cpus-fast`, then exited with code 0 after `quit`.

```sh
qemu-system-aarch64 -machine virt -accel hvf -cpu host -smp 1 -m 256M \
  -nodefaults -display none -nic none -S -qmp stdio
```

The probe created no disk and ran no guest instructions. Guest boot, application delivery, graphics and the other providers remain unverified.

## 3. Proposed gates

| Gate | Exit evidence |
| --- | --- |
| B0 · preserve current builds | CLI and Lab produce the same plan for the blank project. Existing project, metadata, reload and Native AOT checks pass. An untrusted folder starts no process. |
| B1 · decoupled bundles | Build the same small native application from independent CMake and Bazel fixtures. Both pass identical smoke tests from a clean staging folder with the source tree unavailable. Test a path with spaces, cancellation, missing runfile and stale output. Retain .NET-only operation when neither tool is installed. |
| D0 · device lifecycle | Start and stop ten disposable QEMU guests. Report boot and ready times separately. Simulate an agent timeout, cancel and host restart. Recover with no leaked processes, overlays or console endpoints. |
| D1 · real application | Run the same Linux ARM64 bundle in a matching guest twice from clean state. Collect expected stdout, exit code and one requested output. Reject an incompatible RID. Run a deliberately failing application and preserve its exit status. |
| D2 · graphics and second provider | Verify a graphical SAGE2 client separately. Exercise the same headless bundle on Linux with libvirt or crosvm. Publish a per-profile capability matrix and p50/p95 cold launch time, resident memory and deployment time. |

B0 precedes B1. D0 can proceed with a prebuilt guest fixture. D1 needs one valid application producer, so installing Bazel is never a prerequisite for using a VM. Keep host build, target execution and rendering as separately testable features.
