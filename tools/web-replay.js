async ({ case: scenario, ageMs, seed }) => {
    // Run in a fresh Playwright page for each independent native snapshot.
    const { BAClickFX } = await import('/src/fx.js');
    const drag = scenario === 'drag-trail';
    if (drag ? ageMs !== 140 : scenario !== 'click') {
        throw new Error('Unsupported Web replay case');
    }
    let now = 0;
    window.requestAnimationFrame = () => 1;
    performance.now = () => now;
    // Reproducible Web layout only. Desktop uses independent SplitMix64 streams.
    Math.random = () => {
        seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
        return seed / 4294967296;
    };
    const fx = new BAClickFX({
        inputSource: 'manual', effectBackend: 'webgl2', outputCompositing: 'scene',
    });
    const point = x => ({ x, y: 548.5, pointerId: 1 });
    if (!fx.pointerDown(point(drag ? 759 : 975))) {
        throw new Error('Web pointerDown rejected');
    }
    function render() {
        fx._renderFrame(now);
        if (fx.resolvedEffectBackend !== 'webgl2' || !fx.webglEffectRenderer?.available ||
            !fx.webglEffectVisible || fx.config.outputCompositing !== 'scene' ||
            fx.clickTimeMs !== now || fx.trailTimeMs !== now) {
            throw new Error('WebGL2 scene unavailable or fell back during replay');
        }
    }
    if (drag) {
        // Match dragTrailStepTime in src/capture/main.cpp. Keep the Web runtime's
        // real sampled trail; only the native fixture replaces it with two points.
        for (let step = 1; step <= 13; ++step) {
            now = Math.round(140_000_000 * step / 13) / 1_000_000;
            if (step > 1 && !fx.pointerMove(point(759 + 36 * (step - 1)))) {
                throw new Error('Web pointerMove rejected');
            }
            render();
        }
    } else {
        now = ageMs;
        render();
    }

    const gl = fx.webglEffectRenderer.gl;
    const width = gl.drawingBufferWidth;
    const height = gl.drawingBufferHeight;
    if (width !== 1950 || height !== 1097 || fx.dpr !== 1) {
        throw new Error('Replay requires a 1950x1097 viewport at DPR 1');
    }
    const pixels = new Uint8Array(width * height * 4);
    // The scene shader emits sRGB over black. Discard transport alpha without
    // unpremultiplying, and flip the WebGL bottom-first rows for the preview.
    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;
    const context = canvas.getContext('2d');
    const image = context.createImageData(width, height);
    const stride = width * 4;
    function preview() {
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.readPixels(0, 0, width, height, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
        if (gl.getError() !== gl.NO_ERROR || gl.isContextLost()) {
            throw new Error('WebGL2 readback failed');
        }
        for (let i = 3; i < pixels.length; i += 4) pixels[i] = 255;
        for (let y = 0; y < height; ++y) {
            image.data.set(pixels.subarray(y * stride, (y + 1) * stride), (height - 1 - y) * stride);
        }
        context.putImageData(image, 0, 0);
        return canvas.toDataURL('image/png').split(',')[1];
    }

    // Count live simulation elements, including a one-point trail anchor.
    const counts = {
        disk: fx.waves.filter(w => w.ageMs < w.fx.disk.lifetimeMs).length,
        ring: fx.waves.reduce((n, w) => n + (w.ageMs < w.fx.rings.lifetimeMs ? w.rings.length : 0), 0),
        triangle: fx.shards.length,
        trailPoints: fx.trailStrokes.reduce((n, s) => n + (s.renderPoints ?? s.points).length, 0),
    };
    const debug = gl.getExtension('WEBGL_debug_renderer_info');
    const result = {
        width, height, mode: fx.config.outputCompositing, scale: fx._getScale(),
        gpu: gl.getParameter(debug ? debug.UNMASKED_RENDERER_WEBGL : gl.RENDERER),
        counts, png: preview(),
    };
    if (drag) {
        // Re-render at the same time, preserving distance-emitted shards.
        if (!fx.webglEffectRenderer.stats.sceneTrailVertexCount ||
            !fx.setFxParam('trail.trailOpacity', 0)) {
            throw new Error('Unable to isolate the Web trail');
        }
        render();
        if (fx.webglEffectRenderer.stats.sceneTrailVertexCount !== 0) {
            throw new Error('Web trail still present in the no-trail pass');
        }
        result.noTrailPng = preview();
    }
    return result;
}
