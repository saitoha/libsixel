// SPDX-License-Identifier: MIT
// 17 x 13 exercises a partial input word and a partial output workgroup.
const header = new TextEncoder().encode('P6\n17 13\n255\n');
const image = new Uint8Array(header.length + 17 * 13 * 3);
image.set(header);
let seed = 31;
for (let i = header.length; i < image.length; ++i) {
    seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
    image[i] = seed >>> 24;
}

function convert(createConverter, policy, method, lookup = 'none',
                 palette = 'xterm256', input = image, extra = [],
                 inputName = 'input.ppm', viaStdout = false) {
    return new Promise((resolve, reject) => {
        let fs;
        createConverter({
            arguments: ['--gpu-policy=' + policy, '--lookup-policy=' + lookup,
                '--precision-policy=8bit', '-d' + method,
                ...(palette ? ['-b' + palette] :
                    ['-Qheckbert', '-4adaptive-grid:solid=on', '-p16']),
                ...extra, ...(viaStdout ? [] : ['-o', 'output.six']),
                inputName],
            preRun: [module => {
                fs = module.FS;
                fs.writeFile(inputName, input);
            }],
            onRuntimeInitialized: () => {
                // Writing -o output.six fails with EBADF in some Emscripten
                // releases. Callers that must not depend on that path
                // capture stdout in MEMFS, after Emscripten opens its
                // standard streams.
                if (!viaStdout) return;
                fs.close(fs.getStream(1));
                fs.open('output.six', 'w');
            },
            onAbort: reason => reject(Error(String(reason))),
            onExit: status => {
                if (status) reject(Error(method + ' exited with ' + status));
                else resolve(fs.readFile('output.six'));
            }
        }).catch(reject);
    });
}

// Entry points of the WebGPU body stage.
const bodyStages = new Set([
    'classify', 'count_spans', 'span_offsets', 'span_bases', 'write_spans',
    'span_lengths', 'span_order', 'span_order_group', 'byte_offsets', 'span_write',
]);

// force also spells the body of a still image on the device, after palette
// application. Tests of the earlier stages skip its passes, and seen tells
// that the body has started, so later readbacks are its own.
function trackBodyPasses() {
    const device = GPUDevice.prototype;
    const pass = GPUComputePassEncoder.prototype;
    const create = device.createComputePipeline;
    const createAsync = device.createComputePipelineAsync;
    const setPipeline = pass.setPipeline;
    const pipelines = new WeakSet(), passes = new WeakSet();
    const tracker = {
        seen: false,
        isBody: encoder => passes.has(encoder),
        restore() {
            device.createComputePipeline = create;
            device.createComputePipelineAsync = createAsync;
            pass.setPipeline = setPipeline;
        },
    };
    const note = (pipeline, descriptor) => {
        if (bodyStages.has(descriptor.compute.entryPoint))
            pipelines.add(pipeline);
        return pipeline;
    };
    device.createComputePipeline = function (descriptor) {
        return note(create.call(this, descriptor), descriptor);
    };
    device.createComputePipelineAsync = async function (descriptor) {
        return note(await createAsync.call(this, descriptor), descriptor);
    };
    pass.setPipeline = function (pipeline) {
        if (pipelines.has(pipeline)) {
            passes.add(this);
            tracker.seen = true;
        }
        return setPipeline.call(this, pipeline);
    };
    return tracker;
}

async function sha256(bytes) {
    const digest = new Uint8Array(await crypto.subtle.digest('SHA-256', bytes));
    return Array.from(digest, b => b.toString(16).padStart(2, '0')).join('');
}

function solidSamplingImage() {
    // Above the scanner's admission threshold and not word-aligned.
    const width = 1027, height = 1025;
    const header = new TextEncoder().encode(`P6\n${width} ${height}\n255\n`);
    const input = new Uint8Array(header.length + width * height * 3);
    input.set(header);
    let at = header.length;
    for (let y = 0; y < height; ++y) {
        for (let x = 0; x < width; ++x) {
            const tile = (x >> 5) + 33 * (y >> 5);
            input[at++] = tile * 37;
            input[at++] = tile * 71;
            input[at++] = tile * 113;
        }
    }
    return input;
}

async function paletteByteEquivalence(createConverter) {
    const original = GPUQueue.prototype.submit;
    const dispatch = GPUComputePassEncoder.prototype.dispatchWorkgroups;
    const body = trackBodyPasses();
    let submissions = 0;
    const multiGroupPasses = [];
    GPUComputePassEncoder.prototype.dispatchWorkgroups = function (...groups) {
        if (!body.isBody(this) && groups.some(n => n > 1))
            multiGroupPasses.push(groups[0]);
        return dispatch.apply(this, groups);
    };
    GPUQueue.prototype.submit = function (...args) {
        ++submissions;
        return original.apply(this, args);
    };
    try {
        for (const method of ['none', 'a_dither', 'x_dither', 'bluenoise']) {
            const before = submissions;
            const cpu = await convert(createConverter, 'off', method);
            if (submissions !== before) throw Error('GPU used with policy off');
            const gpu = await convert(createConverter, 'force', method);
            if (submissions === before || !cpu.length ||
                cpu.length !== gpu.length || !cpu.every((v, i) => v === gpu[i]))
                throw Error(method + ' submission or SIXEL bytes differ');
            // offload has no size floor: this 221-pixel image is far below
            // the auto palette threshold, yet it still reaches the device.
            const offloadBefore = submissions;
            const offload = await convert(createConverter, 'offload', method);
            if (submissions === offloadBefore ||
                    await sha256(offload) !== await sha256(cpu))
                throw Error(method + ' offload submission or SIXEL bytes differ');
        }
        // Reference digests were generated by the native Vulkan backend with
        // the same PPM, fixed palette, byte precision and forced GPU policy.
        // CPU bucket memoization and Metal projection ties have different
        // contracts. Check the complete SIXEL stream against the byte ABI.
        const settings = ['none', 'a_dither', 'x_dither', 'bluenoise',
                          'bluenoise:strength=0.7:phase=7,31:channel=rgb'];
        const expected = {
            '5bit': [
                '28255c9b3300132ac0fa056f476f06762ddb46af9c361a37abfc5ee000f31e4a',
                '12d786b8395d06ce0dbfbe2678e2a06acc22b1f0a9d1426bf42c0ebe7f040715',
                '0115ec408d676d614427fca312a8da10c9ffb23645ad1a9d460104bef9ffccf8',
                'd32b074af3616d95be56f34655dac1e3ffccca0cdd2752d39672867b8ab09bb1',
                '174c94db471bd780592967cd544d13e7812f43bdd36e65a0e330702761bb4496',
            ],
            '6bit': [
                'faf9d9e961dec039cff0c03848e1e6de8a8071a6862268b76a2e928baca40aa2',
                'a3704ae718f1fcf7cbefa0c07aad2ef2047ced81bf5b044e1bf4448006774610',
                'f40d08139b8c8e99b7dc977d590bf3f5f079058abde0697f9d04707198fbe04a',
                'f56c6f9f7d18a9564384e9a787554a74f59f5abc4e9667da1501df786c03e13b',
                '08cf49fd1d04568842649ea5164a30f6643b9192db887efcc206472f01e861cf',
            ],
            'eytzinger': [
                '8bb48fd78720d4e8b915266e499466b5893c6b21758e2889e1bb9201a6bb90fa',
                'f51364900c74140361974b5e5024e825dbb1587899c5c0b597f5938b0322d06d',
                '8e63981c8d9b0901a917741ec733fdaf30c290788555250ba5330a7308403d30',
                '869f18a8405fa65cba0b94fe5d9931f0ec720f2993e5931b0dd82c5050ed5b73',
                'f02a14d90f3558821684db144d8b038211e1cabac1017a4dc2ccf80b2ad83288',
            ],
            'mahalanobis': [
                '3d354d3e1516685f0c71a0270daa4fd527a9dfad758350ddbdd51b8187f539db',
                '2167c5c74ab43dfde28cb2edb58c488f3e41cccc8c713b31733f4f06332afa46',
                'c22af9820e10bf7f731b61526c1e0316894bc2e5d3273ecaadfc5f27c3b983e3',
                '3d354d3e1516685f0c71a0270daa4fd527a9dfad758350ddbdd51b8187f539db',
                '30a072695f3a62906cbe4052352a992cfb7fa108576e1a656918d318c25c2899',
            ],
        };
        // These exact byte lookups choose the same register on distance ties.
        expected.ordered = expected.mahalanobis;
        expected.delaunay = expected.ordered;
        expected.rbc = expected.ordered;
        expected.vptree = expected.ordered;
        expected.certlut = expected.ordered;
        expected.gridlut = expected.ordered;
        for (const [lookup, digests] of Object.entries(expected)) {
            for (const [i, method] of settings.entries()) {
                const before = submissions, priorPasses = multiGroupPasses.length;
                const policy = i === 0 ? 'auto:palette_threshold=0' : 'force';
                const bytes = await convert(createConverter, policy, method, lookup);
                const hex = await sha256(bytes);
                // The 221-pixel point apply takes one workgroup. Only the
                // table builder spans multiple groups, once per fresh module.
                if ((lookup === '5bit' || lookup === '6bit') &&
                        multiGroupPasses.length - priorPasses !== 1)
                    throw Error(lookup + ' did not build its cell table exactly once');
                if (before === submissions || hex !== digests[i])
                    throw Error(lookup + '/' + method + ' differs from Vulkan');
            }
        }
        const short = await convert(createConverter, 'off', 'none', 'none', 'xterm16');
        // The 32^3 and 16^3 seed tables take 256 and 32 groups of 128 cells.
        // RBC assigns the 16 colors in a single group before packing rows.
        for (const [lookup, groups] of [['ordered', '16,256'],
                                        ['delaunay', '16,16,32'],
                                        ['rbc', '16,256'],
                                        ['vptree', '16,256'],
                                        ['certlut', '2,128'],
                                        ['gridlut', '128']]) {
            const before = multiGroupPasses.length;
            const gpu = await convert(createConverter, 'force', 'none', lookup, 'xterm16');
            if (multiGroupPasses.slice(before).join(',') !== groups ||
                    gpu.length !== short.length || !gpu.every((v, i) => v === short[i]))
                throw Error(lookup + ' short-palette builders or output differ');
        }
        // R64 builds the boundary table only when refinement is enabled.
        // The two Vulkan digests differ because refinement changes labels.
        for (const [options, groups, digest] of [
            ['', '128,128,128,2048',
             '29b5dc8c2ae64f5d77d9a8eddae0729f6e9c18bdced23ae39f23bd1f3e000840'],
            [':refine=0', '128,128,128',
             'a236d33d785a16971185d88200d3677adfb52ce85671a7c6cd2435d45e832cc8'],
        ]) {
            const before = multiGroupPasses.length;
            const gpu = await convert(createConverter, 'force', 'none',
                'fhedt' + options, 'xterm16');
            if (multiGroupPasses.slice(before).join(',') !== groups ||
                    await sha256(gpu) !== digest)
                throw Error('fhedt' + options + ' builders or output differ');
        }
        const sample = solidSamplingImage();
        const before = multiGroupPasses.length;
        const cpu = await convert(createConverter, 'off', 'none', 'none', '', sample);
        const gpu = await convert(createConverter, 'force', 'none', 'none', '', sample);
        // 1027 columns scanned at stride three take eleven groups of 32.
        if (!multiGroupPasses.slice(before).includes(11) ||
                await sha256(gpu) !== await sha256(cpu))
            throw Error('WebGPU solid-region sampling or SIXEL output differs');
        return 'ok 1 - WebGPU palette application preserves SIXEL bytes';
    } finally {
        GPUComputePassEncoder.prototype.dispatchWorkgroups = dispatch;
        GPUQueue.prototype.submit = original;
        body.restore();
    }
}

// Asyncify must propagate errors raised after the adapter request resumes main.
async function forceExitStatus(createConverter) {
    const status = await new Promise((resolve, reject) => {
        createConverter({
            arguments: ['--gpu-policy=force', '--lookup-policy=fhedt:weights=3/1/1',
                '-dnone', '-bxterm256', '-o', 'output.six', 'input.ppm'],
            preRun: [module => module.FS.writeFile('input.ppm',
                'P6\n1 1\n255\nabc')],
            onExit: resolve,
            onAbort: reason => reject(Error(String(reason)))
        }).catch(reject);
    });
    if (status !== 1) throw Error('unexpected exit status ' + status);
    return 'ok 1 - force propagates the unsupported lookup exit status';
}

// Digests cover the whole SIXEL stream from the native Vulkan CLI using
// the same RGB888 fixture, palette, lookup and diffusion options.
const cases = [
    ['none', 'fs',
     '20b9ac9487e84ddaa8947848cc4998738431861b57e856405a9cc6496e4a9eee'],
    ['none', 'fs:perturb=0.5',
     '2288a37b68c077eb3281c267cf322e0bd9c655ad3f570e7198cb4be0c5340820',
     [], 'offload'],
    ['none', 'fs',
     'fcc16062d0b0d3b87e28bc58a2ed9b30d33e16eaea21c2571dd8d6e851d2a9ff',
     ['--clamp-policy=none'], 'offload'],
    ['none', 'fs:perturb=0.5',
     'c8f17276f474be5775ef296c060a4054844b948a062a2d8e5a5b75ec19ec95c2',
     ['--clamp-policy=none'], 'offload'],
    ['ordered', 'atkinson',
     '7b60ed5498c6b8f5002a8bcf78d1419ec14cef905dd6eb358ddc273bd74751f5'],
    ['5bit', 'burkes',
     '9a3258d0f9fda01b9c6b742edab09ba7c4b530a23118ba8860c563d15df24478'],
    ['6bit', 'sierra:variant=2',
     'aca631b033a26553d90298b091753cee65c09f603a3f4e24e664e60339bd0e33'],
    ['eytzinger', 'lso2',
     '04c8a50266857b79c1d9d0ada34bab4698a003bb2e3a55040787e77f0d933bef'],
    ['mahalanobis', 'jajuni',
     '76cf32fcf061c2ed06f0ae1b468d4a362661327771ffc48702e804cb62c7eff0'],
    ['vptree', 'stucki',
     '2852fbc3ba6df490b15f1e6aaaee92c5de9368a746acb868e02c835254785c5a'],
    ['rbc', 'sierra:variant=1',
     '610c5666cb8cb2c5dbe1cdef36e996ec5ad25ffe7a26c43d0ad52a3b2f0e187c'],
    ['certlut', 'sierra:variant=3',
     'eb9085a997622f920e2385a10f94e4cb2d8c93ff2e5166ad4c4b8245300dde26'],
    ['gridlut', 'fs',
     '20b9ac9487e84ddaa8947848cc4998738431861b57e856405a9cc6496e4a9eee'],
    ['delaunay', 'atkinson',
     '7b60ed5498c6b8f5002a8bcf78d1419ec14cef905dd6eb358ddc273bd74751f5'],
    ['blockcull', 'lso2:gain=small-error',
     '86a4529c928c80418d28585da516676a0fdc638c86f5b3c1463f7f6a71e0cc9e'],
    ['fhedt', 'lso2',
     '8d445e3d22cc9dc38fd90a244b467275f43a62e6188793b4613b0895fba51811'],
];

async function diffusionEquivalence(createConverter) {
    const proto = GPUComputePassEncoder.prototype;
    const original = proto.dispatchWorkgroups;
    const map = GPUBuffer.prototype.mapAsync;
    const body = trackBodyPasses();
    const grids = [], reads = [];
    GPUBuffer.prototype.mapAsync = function (mode, ...args) {
        if (mode === GPUMapMode.READ && !body.seen) reads.push(this.size);
        return map.call(this, mode, ...args);
    };
    proto.dispatchWorkgroups = function (...args) {
        if (!body.isBody(this)) grids.push(args.slice(0, 2).join("x"));
        return original.apply(this, args);
    };
    try {
        for (const [lookup, method, expected, extra = [], policy = 'force'] of cases) {
            const before = grids.length;
            reads.length = 0;
            body.seen = false;
            const bytes = await convert(createConverter, policy, method,
                                        lookup, 'xterm256', image, extra);
            const hex = await sha256(bytes);
            // Builders precede initialization. Point phases select one of
            // four 1024-position buckets; the collective keeps its 8x8 tile.
            const phases = grids.slice(-9, -1);
            const shape = lookup === 'blockcull' ? '3x2' : '16x1';
            // 221 indexes padded to a word plus the validation word.
            if (grids.length - before < 10 || !phases.every(g => g === shape) ||
                    reads.at(-1) !== 228 || hex !== expected)
                throw Error([lookup + '/' + method, ...extra].join(' ') +
                    ' dispatch or output differs');
        }
        return 'ok 1 - WebGPU diffusion matches Vulkan';
    } finally {
        GPUBuffer.prototype.mapAsync = map;
        proto.dispatchWorkgroups = original;
        body.restore();
    }
}

async function autoOutputFallback(createConverter) {
    const proto = GPUComputePassEncoder.prototype;
    const dispatch = proto.dispatchWorkgroups;
    let submissions = 0;
    proto.dispatchWorkgroups = function (...args) {
        ++submissions;
        return dispatch.apply(this, args);
    };
    try {
        // Normal gamma must run actual diffusion compute passes. This
        // positive control keeps a CPU-only run from masking a regression.
        const control = await convert(createConverter, 'auto', 'fs', 'ordered');
        if (submissions < 8 || !control.length)
            throw Error('gamma output did not dispatch GPU diffusion');
        for (const extra of [['-O'], ['-U', 'srgb-linear'], ['-U', 'smpte-c']]) {
            const cpu = await convert(createConverter, 'off', 'fs', 'ordered',
                                      'xterm256', image, extra);
            // offload prefers the device but, unlike force, must not
            // fail on outputs the GPU path does not support.
            for (const policy of ['auto', 'offload']) {
                const gpu = await convert(createConverter, policy, 'fs',
                                          'ordered', 'xterm256', image, extra);
                if (!cpu.length || cpu.length !== gpu.length ||
                        !cpu.every((v, i) => v === gpu[i]))
                    throw Error(policy + ' ' + extra.join(' ') +
                        ' CPU fallback output differs');
            }
        }
        return 'ok 1 - WebGPU auto and offload fall back for unsupported outputs';
    } finally {
        proto.dispatchWorkgroups = dispatch;
    }
}

function bodyAnimation(width, height, frames) {
    const pixels = width * height;
    // GIF LZW uses little-endian codes. Clear the dictionary before it
    // grows past nine bits so only literal, clear and end codes are needed.
    const lzw = new Uint8Array(Math.ceil((pixels + Math.ceil(pixels / 254) + 1) * 9 / 8));
    const screen = [width & 255, width >> 8, height & 255, height >> 8];
    const gif = new Uint8Array(13 + 256 * 3 + 1 +
        frames * (20 + lzw.length + Math.ceil(lzw.length / 255)));
    gif.set(new TextEncoder().encode('GIF89a'));
    gif.set([...screen, 0xf7, 0, 0], 6);
    // Use exact xterm16 RGB values in the required 256-entry global table.
    gif.set([
        0, 0, 0, 128, 0, 0, 0, 128, 0, 128, 128, 0,
        0, 0, 128, 128, 0, 128, 0, 128, 128, 192, 192, 192,
        128, 128, 128, 255, 0, 0, 0, 255, 0, 255, 255, 0,
        0, 0, 255, 255, 0, 255, 0, 255, 255, 255, 255, 255,
    ], 13);
    let at = 13 + 256 * 3;
    for (let frame = 0; frame < frames; ++frame) {
        // The built-in GIF loader composites descriptors onto the logical
        // screen. Each descriptor is opaque, full-canvas, and leaves the
        // canvas in place. Adjacent frames use disjoint half-palettes in
        // each band so every pixel changes even if emission uses a diff.
        const descriptor = [
            0x21, 0xf9, 4, 4, 0, 0, 0, 0, // Keep canvas, no transparency.
            0x2c, 0, 0, 0, 0, ...screen, 0, 8,
        ];
        gif.set(descriptor, at);
        at += descriptor.length;
        let out = 0, bits = 0, pending = 0;
        const code = value => {
            pending |= value << bits;
            bits += 9;
            while (bits >= 8) {
                lzw[out++] = pending & 255;
                pending >>>= 8;
                bits -= 8;
            }
        };
        for (let i = 0; i < pixels; ++i) {
            if (i % 254 === 0) code(256);
            const x = i % width, y = Math.floor(i / width);
            const base = 8 * ((Math.floor(y / 6) + frame) & 1);
            // Fine patterns give the other frames many mask bytes to
            // spell, but gaps <= 9 merge to eight spans per band. The
            // 12-column stripes on frame two give 86 spans at width 1024.
            const color = frame === 1 ? Math.floor(x / 12) : x + 3 * y + frame;
            code(base + (color & 7));
        }
        code(257);
        if (bits) lzw[out++] = pending;
        for (let i = 0; i < out; i += 255) {
            const block = lzw.subarray(i, i + 255);
            gif[at++] = block.length;
            gif.set(block, at);
            at += block.length;
        }
        gif[at++] = 0;
    }
    gif[at] = 0x3b;
    return gif;
}

async function bodySpellEquivalence(createConverter) {
    const device = GPUDevice.prototype;
    const pass = GPUComputePassEncoder.prototype;
    const encoder = GPUCommandEncoder.prototype;
    const create = device.createComputePipeline;
    const createAsync = device.createComputePipelineAsync;
    const setPipeline = pass.setPipeline;
    const dispatch = pass.dispatchWorkgroups;
    const copy = encoder.copyBufferToBuffer;
    const createBuffer = device.createBuffer;
    const pipelines = new WeakMap(), passes = new WeakMap();
    const dispatches = new Map(), bandReadbacks = [];
    // A resident index plane keeps one invalid-index word per palette chunk
    // in the only buffer created for copies alone. Its copies tell where the
    // indexes went: palette chunks write it, the body reads it with its
    // length word, and a host consumer reads it with the indexes.
    const U = GPUBufferUsage;
    const statusUsage = U.COPY_SRC | U.COPY_DST;
    const copies = new WeakSet();
    const route = {resident: 0, readback: 0, bound: 0, synced: 0};
    let bodyDevice;
    device.createBuffer = function (descriptor) {
        const buffer = createBuffer.call(this, descriptor);
        if (descriptor.usage === statusUsage) copies.add(buffer);
        return buffer;
    };
    device.createComputePipeline = function (descriptor) {
        const pipeline = create.call(this, descriptor);
        const entry = descriptor.compute.entryPoint;
        pipelines.set(pipeline, entry);
        if (entry === 'span_write') bodyDevice = this;
        return pipeline;
    };
    device.createComputePipelineAsync = async function (descriptor) {
        const pipeline = await createAsync.call(this, descriptor);
        const entry = descriptor.compute.entryPoint;
        pipelines.set(pipeline, entry);
        if (entry === 'span_write') bodyDevice = this;
        return pipeline;
    };
    pass.setPipeline = function (pipeline) {
        passes.set(this, pipelines.get(pipeline));
        return setPipeline.call(this, pipeline);
    };
    pass.dispatchWorkgroups = function (...groups) {
        const entry = passes.get(this);
        if (bodyStages.has(entry))
            dispatches.set(entry, (dispatches.get(entry) ?? 0) + 1);
        return dispatch.apply(this, groups);
    };
    encoder.copyBufferToBuffer = function (source, offset, target, targetOffset, size) {
        if (copies.has(target)) ++route.resident;
        else if (copies.has(source))
            ++route[targetOffset === 4 ? 'bound' : 'synced'];
        else if (size === 4 && (target.usage & U.MAP_READ) &&
                 targetOffset === target.size - 4) ++route.readback;
        // The host dispatches both ordering pipelines for every frame.
        // Read the first two band bases alongside its length readback to
        // tell which shader actually handled the first band.
        if (bandReadbacks.length < (dispatches.get('span_write') ?? 0) &&
                size === 4 && offset === source.size - 8) {
            const bands = bodyDevice.createBuffer({
                size: 20, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ,
            });
            copy.call(this, source, 0, bands, 0, 20);
            bandReadbacks.push(bands);
        }
        return copy.call(this, source, offset, target, targetOffset, size);
    };
    const encode = (policy, input, extra) => convert(createConverter, policy,
        'none', 'none', 'xterm16', input, ['-7', '-g', ...extra], 'input.gif',
        true);
    const reset = () => {
        dispatches.clear();
        for (const key in route) route[key] = 0;
    };
    try {
        const frames = 5;
        const animation = bodyAnimation(1024, 1024, frames);
        const cpu = await encode('off', animation, []);
        let images = 0;
        for (let at = cpu.indexOf(0x1b); at !== -1; at = cpu.indexOf(0x1b, at + 1)) {
            if (cpu[at + 1] === 0x50) ++images;
        }
        if (images !== frames)
            throw Error('CPU SIXEL animation emitted ' + images + ' of ' + frames + ' frames');
        if (dispatches.size) throw Error('policy off dispatched a WebGPU body pipeline');
        const gpu = await encode('force', animation, []);
        if (await sha256(cpu) !== await sha256(gpu))
            throw Error('CPU and WebGPU SIXEL animation digests differ');
        if (!dispatches.has('classify'))
            throw Error('WebGPU body did not dispatch classify');
        if (!dispatches.has('span_write'))
            throw Error('WebGPU body did not dispatch span_write');
        if (!dispatches.has('span_order_group'))
            throw Error('WebGPU body did not dispatch span_order_group');
        if (!dispatches.has('span_order'))
            throw Error('WebGPU body did not dispatch span_order');
        // A third attempt proves neither early frame failed and parked
        // the consumer on the CPU for the rest of the animation.
        if (bandReadbacks.length < 3)
            throw Error('WebGPU body did not complete its first two frames');
        // Resident route: every frame applied its palette into the plane
        // without the per-chunk index readback. force measures no CPU
        // chain, so the device body bound the plane on every frame and no
        // host consumer read it back.
        if (route.resident < frames || route.readback)
            throw Error('palette indexes were not kept on the device: ' +
                JSON.stringify(route));
        if (route.bound !== frames || route.synced)
            throw Error('force did not spell every frame on the device: ' +
                JSON.stringify(route));
        const [groupSpans, singleSpans] = await Promise.all(
            bandReadbacks.slice(1, 3).map(async bands => {
                await bands.mapAsync(GPUMapMode.READ);
                const bases = new Uint32Array(bands.getMappedRange());
                const count = bases[4] - bases[0];
                bands.unmap();
                return count;
            }));
        if (groupSpans !== 86)
            throw Error('span_order_group fixture expected 86 spans, got ' + groupSpans);
        if (singleSpans !== 8)
            throw Error('span_order fixture expected 8 spans, got ' + singleSpans);
        // offload, like force, measures no CPU chain: the device spells
        // every frame from the resident plane.
        reset();
        const offload = await encode('offload', animation, []);
        if (await sha256(cpu) !== await sha256(offload))
            throw Error('offload WebGPU SIXEL animation digest differs');
        if (route.resident < frames || route.readback ||
                route.bound !== frames || route.synced)
            throw Error('offload did not spell every frame on the device: ' +
                JSON.stringify(route));
        // auto emits the first two frames on the CPU, reading the plane
        // back: the first is a discarded cold sample and the second
        // measures the chain. A warm 1024 x 1024 chain of this fixture
        // stays below the 4 ms floor, so auto measures a 2048 x 1024 one,
        // which admits the device for the following frames.
        const wide = bodyAnimation(2048, 1024, frames);
        const wideOff = await encode('off', wide, []);
        reset();
        const auto = await encode('auto', wide, []);
        if (await sha256(wideOff) !== await sha256(auto))
            throw Error('auto WebGPU SIXEL animation digest differs');
        if (route.resident < frames || route.readback)
            throw Error('auto kept no palette indexes on the device: ' +
                JSON.stringify(route));
        if (route.bound < 3 || !route.synced)
            throw Error('auto resident indexes missed the body or the ' +
                'CPU frame: ' + JSON.stringify(route));
        // One pixel row below the default auto floor of 262144 pixels, and
        // one row below a raised floor of 1048576.
        const tiny = bodyAnimation(511, 512, 3);
        const small = bodyAnimation(1023, 1024, 3);
        const tinyOff = await encode('off', tiny, []);
        const smallOff = await encode('off', small, []);
        for (const [label, policy, input, off, admitted] of [
            ['auto below the default threshold', 'auto', tiny, tinyOff, false],
            ['auto below a raised threshold', 'auto:B1048576', small, smallOff,
             false],
            ['auto at the default threshold', 'auto', small, smallOff, true],
            ['force without a size floor', 'force', small, smallOff, true],
            ['offload without a size floor', 'offload', tiny, tinyOff, true],
            ['offload ignores a raised threshold', 'offload:B1048576', small,
             smallOff, true],
        ]) {
            reset();
            // These cases observe the size floor, not the cost comparison:
            // pin the automatic choice so a fast CPU chain cannot decline.
            const output = await encode(policy, input,
                ['--env', '_SIXEL_TEST_GPU_HEADROOM=gpu']);
            if (dispatches.has('span_write') !== admitted)
                throw Error(label + (admitted ? ' did not dispatch' :
                    ' dispatched') + ' the WebGPU body');
            if (await sha256(off) !== await sha256(output))
                throw Error(label + ' SIXEL digest differs from the CPU');
        }
        // Retained history (6delta) stages host indexes after the body, so
        // every resident frame must be read back before staging.
        {
            const input = bodyAnimation(1024, 1024, 3);
            const extra = ['-Zdelta'];
            const off = await encode('off', input, extra);
            reset();
            const force = await encode('force', input, extra);
            if (route.resident && route.synced < 3)
                throw Error('6delta staged indexes left on the device: ' +
                    JSON.stringify(route));
            if (!off.length || await sha256(off) !== await sha256(force))
                throw Error('6delta SIXEL digest differs from the CPU');
        }
        for (const [label, width, height, extra] of [
            ['over width limit', 2049, 512, []],
            ['OR mode', 1024, 1024, ['-O']],
        ]) {
            const input = bodyAnimation(width, height, 2);
            const off = await encode('off', input, extra);
            reset();
            const force = await encode('force', input, extra);
            if (dispatches.size)
                throw Error(label + ' dispatched WebGPU body stages: ' +
                    [...dispatches.keys()].join(', '));
            if (route.resident)
                throw Error(label + ' kept palette indexes on the device');
            if (!off.length || await sha256(off) !== await sha256(force))
                throw Error(label + ' CPU fallback SIXEL digest differs');
        }
        return 'ok 1 - WebGPU body composition and spelling preserve SIXEL bytes';
    } finally {
        encoder.copyBufferToBuffer = copy;
        device.createBuffer = createBuffer;
        pass.dispatchWorkgroups = dispatch;
        pass.setPipeline = setPipeline;
        device.createComputePipelineAsync = createAsync;
        device.createComputePipeline = create;
        for (const bands of bandReadbacks) bands.destroy();
    }
}

// Both entry points report the same TAP result, including capability skips.
export async function runTest(name, createConverter) {
    try {
        if (!await globalThis.navigator?.gpu?.requestAdapter())
            return 'ok 1 # SKIP no WebGPU adapter';
        const tests = {paletteByteEquivalence, forceExitStatus,
                       diffusionEquivalence, autoOutputFallback, bodySpellEquivalence};
        return await tests[name](createConverter);
    } catch (error) {
        return 'not ok 1 - ' + String(error).replace(/[\r\n]+/g, ' ');
    }
}
