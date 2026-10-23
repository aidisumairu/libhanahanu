# GPU Backend Design Recommendations for Coding Agents

## Goal

Build a smooth, maintainable C++ graphics backend for a game engine
supporting:

-   OpenGL
-   Direct3D 11
-   Direct3D 12
-   Vulkan

The main performance goal is to minimize frame-time spikes and stutter,
especially from shader compilation, pipeline creation, resource
streaming, CPU--GPU synchronization, and excessive driver overhead.

This document is implementation guidance for coding agents. **Inspect
the existing codebase and conventions before changing anything.** Prefer
incremental, testable changes over a large rewrite. Do not assume an API
feature or abstraction already exists.

## Core principles

1.  **Measure before optimizing.** Instrument CPU frame time, GPU frame
    time where available, render-thread time, pipeline creation, shader
    compilation, resource uploads, and waits.
2.  **Keep expensive preparation out of the render-critical path.**
    Prepare shader variants, pipelines, and resources before they are
    first needed whenever practical.
3.  **Cache reusable work.** Avoid recompiling shaders, recreating
    equivalent pipeline objects, or rebuilding identical resources.
4.  **Avoid unnecessary CPU--GPU synchronization.** Do not wait for the
    GPU unless correctness or a genuine dependency requires it.
5.  **Respect API differences.** Share high-level concepts, but do not
    force OpenGL, D3D11, D3D12, and Vulkan into an abstraction that
    hides essential differences.
6.  **Make performance changes observable.** Add counters, logs, timing
    scopes, and reproducible tests where appropriate.
7.  **Preserve correctness and lifetime safety.** GPU resources must not
    be destroyed or reused while in-flight work can still access them.

## Suggested architecture

Use an engine-level graphics interface with API-specific
implementations.

``` cpp
enum class GraphicsAPI
{
    OpenGL,
    D3D11,
    D3D12,
    Vulkan
};

struct GraphicsPipelineDesc
{
    ShaderHandle vertexShader;
    ShaderHandle fragmentShader;

    VertexLayout vertexLayout;
    RenderTargetLayout renderTargets;

    BlendState blend;
    DepthStencilState depthStencil;
    RasterizerState rasterizer;
};

class IGraphicsBackend
{
public:
    virtual ~IGraphicsBackend() = default;

    virtual PipelineHandle createPipeline(
        const GraphicsPipelineDesc& desc) = 0;

    virtual void bindPipeline(PipelineHandle pipeline) = 0;

    virtual void draw(const DrawDesc& desc) = 0;
};
```

This is illustrative pseudocode, not a drop-in implementation. Types
such as `ShaderHandle`, `VertexLayout`, `PipelineHandle`, and `DrawDesc`
must be defined by the engine.

### Pipeline manager responsibilities

Place a `PipelineManager` or equivalent service above the API backends.
It should:

-   Deduplicate equivalent pipeline requests.
-   Return cached pipelines when available.
-   Queue eligible missing pipelines for preparation on worker threads.
-   Track cache hits, misses, compilation duration, and creation
    failures.
-   Persist cache data where the API supports it and where it is safe to
    do so.
-   Avoid blocking the render thread while waiting for pipeline
    creation.
-   Define a clear policy for a pipeline that is not ready yet: preload
    it, use a suitable fallback, or defer the draw. Do not silently
    introduce a blocking wait.
-   Invalidate cache entries when shader inputs, pipeline descriptions,
    engine formats, or relevant compatibility keys change.

A cache hash can speed up lookup, but always verify the full key after a
hash match.

## Shader and pipeline preparation

Shader compilation and graphics pipeline creation are separate costs and
should be measured separately.

### Recommended workflow

1.  Compile and validate shader source during an offline build step when
    practical.
2.  Represent shader variants and material features explicitly.
3.  Identify likely pipeline combinations from built-in materials,
    content metadata, or a controlled warm-up pass.
4.  Prepare known pipelines during loading screens or on background
    workers when the API and engine's threading model permit it.
5.  Use ready pipelines during gameplay rather than compiling or
    creating them on first use.
6.  Cache compiled artifacts and pipeline data using appropriate
    API-specific compatibility keys.
7.  Record and report unexpected runtime compilation or pipeline
    creation.

Do not assume that one compiled shader binary or pipeline cache is
portable across all four APIs, driver versions, GPU vendors, or devices.

### Avoid permutation explosion

Features such as skinning, alpha testing, shadow modes, and material
options can multiply shader and pipeline variants. Prefer a small set of
common variants. Add specialized variants when profiling shows a
measurable benefit.

## API-specific guidance

### OpenGL

-   Compile and link programs during loading where practical.
-   Cache program and state combinations at the engine level.
-   Warm up important shader/material combinations where appropriate.
-   Avoid unnecessary state changes and redundant driver calls.
-   Respect context ownership and context-sharing rules when using
    worker threads.
-   Be aware that driver work may still happen during draw submission
    even if shader compilation occurred earlier.

### Direct3D 11

-   Create shader objects and reusable state objects before first use
    when practical.
-   Cache shader variants and state combinations.
-   Avoid redundant state-setting calls.
-   Coordinate access to the immediate device context correctly; do not
    assume it is safe for arbitrary concurrent use.
-   Profile driver overhead and draw-call submission time.

### Direct3D 12

-   Prepare Pipeline State Objects (PSOs) before they are needed during
    gameplay.
-   Use supported pipeline-library and cached-data mechanisms where
    appropriate.
-   Keep CPU descriptor/resource management and GPU lifetime tracking
    explicit.
-   Use fences to determine when resources and upload allocations can
    safely be reused.
-   Avoid waiting for every frame to finish if the engine can safely
    keep multiple frames in flight.

### Vulkan

-   Use `VkPipelineCache` and persist its data when appropriate.
-   Create known pipelines ahead of time and prepare eligible work
    asynchronously.
-   Follow Vulkan's external-synchronization requirements for objects
    and queues.
-   Track resource states, queue ownership, and memory lifetime
    explicitly.
-   Avoid pipeline creation in the render-critical path when possible.

## Resource streaming and upload work

-   Perform file I/O, decoding, and other CPU-heavy asset preparation on
    worker threads where practical.
-   Separate CPU-side resource preparation from GPU upload and final
    readiness.
-   Use suitable upload buffers and staging strategies for the target
    API.
-   Do not overwrite or recycle upload memory until the GPU has finished
    reading it.
-   Avoid synchronous readbacks and blocking mappings in normal
    rendering paths.
-   Track upload duration, bytes uploaded, queue depth, and stalls.
-   Add backpressure or prioritization if resource requests can
    overwhelm memory or upload bandwidth.

Threading and upload strategy must follow the constraints of each
graphics API and the existing engine architecture.

## CPU--GPU synchronization and frames in flight

-   Identify every CPU wait on GPU work and measure its duration.
-   Use fences or equivalent completion mechanisms to protect resource
    reuse.
-   Use per-frame or ring-buffered allocations where appropriate.
-   Avoid waiting for the GPU at the end of every frame unless required.
-   Avoid synchronous GPU readbacks in the hot path.
-   Ensure that deferred destruction waits for relevant GPU work to
    complete.
-   Keep synchronization correct first; optimize only after correctness
    is established.

## Instrumentation and diagnosis

Collect at least:

-   CPU frame time.
-   GPU frame time, if supported by the chosen profiler/API.
-   Render-thread time.
-   Shader compile duration and count.
-   Pipeline creation duration and count.
-   Pipeline cache hit/miss count.
-   Resource upload time and bytes.
-   CPU wait time for GPU completion.
-   Draw-call count and relevant state-change counts.
-   Frame-time percentiles (including p95 and p99) and maximum observed
    spikes.

A 60 FPS frame budget is approximately 16.67 ms; a 144 FPS budget is
approximately 6.94 ms. Average FPS alone can hide significant stutter,
so inspect frame-time graphs and percentiles.

### Symptom-to-investigation guide

  -----------------------------------------------------------------------
  Symptom                             First areas to investigate
  ----------------------------------- -----------------------------------
  Stutter the first time a material   Runtime shader compilation,
  or effect appears                   pipeline creation, shader variants,
                                      cache misses

  Stutter with many visible objects   CPU submission overhead, draw-call
                                      count, state changes, GPU workload

  Stutter while moving through a      Asset streaming, texture/mesh
  world                               uploads, memory pressure, pipeline
                                      variants

  Regular stutter in an empty scene   Frame pacing, synchronization,
                                      allocator behavior, background
                                      jobs, present/v-sync configuration

  GPU consistently takes too long     Shader complexity, fill rate,
                                      bandwidth, render-target cost, GPU
                                      profiler results

  CPU is busy while GPU is            Render-thread bottleneck, driver
  underutilized                       overhead, resource preparation,
                                      excessive synchronization
  -----------------------------------------------------------------------

Use profiling tools such as RenderDoc for frame inspection and the
relevant GPU-vendor/API profilers for timing and hardware counters.
Choose tools that support the target API and platform.

## Suggested implementation order

Implement incrementally, validating each step:

1.  Add timing scopes and counters before major optimization work.
2.  Build a minimal working renderer and establish a repeatable
    baseline.
3.  Add shader and pipeline cache keys and cache-hit/miss reporting.
4.  Move shader compilation and eligible pipeline preparation out of the
    gameplay-critical path.
5.  Add asynchronous asset preparation and upload tracking.
6.  Review frame-in-flight management, fences, and resource lifetime
    rules.
7.  Profile each API independently and apply targeted optimizations.
8.  Add regression tests or benchmark scenes for first-use stutter and
    resource-heavy scenes.

## Coding-agent instructions

Before making changes:

1.  Inspect repository structure, build system, current backend
    interfaces, threading model, resource ownership, and existing tests.
2.  Identify the active API implementation(s) and platform constraints.
3.  Locate current shader compilation, pipeline creation, upload, and
    synchronization paths.
4.  Establish a baseline or add instrumentation before changing
    behavior.
5.  Propose a small implementation plan tied to observed code and
    measurable symptoms.

When implementing:

-   Follow existing naming, formatting, error-handling, and logging
    conventions.
-   Keep API-specific code in the appropriate backend unless the project
    already uses a different established design.
-   Avoid introducing unnecessary abstractions or speculative
    optimization systems.
-   Do not add a worker thread unless ownership, synchronization,
    shutdown, and failure handling are defined.
-   Make cache keys complete and deterministic; account for shader
    versioning and relevant device/driver compatibility.
-   Handle pipeline creation failures explicitly.
-   Never use a pipeline, descriptor, command context, or allocation
    before it is ready.
-   Never reuse GPU-visible memory before completion is established.
-   Keep changes small and explain any API-specific limitations.

After implementing:

-   Build the affected targets.
-   Run relevant tests and validation layers/debug layers where
    available.
-   Test repeated pipeline requests to confirm cache hits.
-   Test a first-use material/effect scenario and verify whether the
    frame-time spike is reduced.
-   Report measurements before and after, including
    hardware/API/configuration where known.
-   State any untested behavior and remaining risks honestly.

## Definition of done

A change is not complete merely because the code compiles. Where
relevant, confirm that:

-   Repeated equivalent pipeline requests reuse cached results.
-   Pipeline creation and shader compilation are observable.
-   The render-critical path does not unexpectedly block on preparation.
-   Resource lifetime and synchronization remain correct.
-   Cache invalidation handles changed inputs.
-   Debug builds report useful failures rather than silently falling
    back.
-   Benchmarks show a measured improvement or clearly explain why the
    change is preparatory rather than a demonstrated optimization.

## Final principle

**Measure first, prepare expensive work early, cache reusable results,
minimize unnecessary waits, and preserve the differences between
graphics APIs.** Avoid speculative optimization. Target the specific
cause of frame-time spikes shown by profiling.
