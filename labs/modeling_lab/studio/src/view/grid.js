// Infinite ground grid on z = 0, drawn as a full-screen quad that ray-marches to the plane in the shader.
// Minor lines = snap size, major every 1 m, axis lines X red / Y green. Lines fade with distance and at grazing angles.
import * as THREE from 'three';

export function gridMaterial() {
  return new THREE.ShaderMaterial({
    transparent: true, depthWrite: false, depthTest: true,
    uniforms: {
      uCam: { value: new THREE.Vector3() },
      uMinor: { value: 0.16 },
      uViewProj: { value: new THREE.Matrix4() },
    },
    vertexShader: /* glsl */`
      varying vec3 vNear; varying vec3 vFar;
      vec3 unproject(vec2 p, float z) {
        vec4 w = inverse(projectionMatrix * viewMatrix) * vec4(p, z, 1.0);
        return w.xyz / w.w;
      }
      void main() {
        vNear = unproject(position.xy, -1.0);
        vFar = unproject(position.xy, 1.0);
        gl_Position = vec4(position.xy, 0.0, 1.0);
      }`,
    fragmentShader: /* glsl */`
      uniform vec3 uCam; uniform float uMinor; uniform mat4 uViewProj;
      varying vec3 vNear; varying vec3 vFar;
      // Anti-aliased line strength for a grid of the given step; fades out when cells get denser
      // than ~10 px on screen, so the grid never turns into a moire carpet (adaptive, like Blender).
      float grid(vec2 p, float step, float widthPx) {
        vec2 c = p / step;
        vec2 d = max(fwidth(c), vec2(1e-6));
        vec2 g = abs(fract(c - 0.5) - 0.5) / d;
        float l = 1.0 - min(min(g.x, g.y) / widthPx, 1.0);
        float cellPx = 1.0 / max(d.x, d.y);
        return l * smoothstep(5.0, 16.0, cellPx);
      }
      void main() {
        float t = -vNear.z / (vFar.z - vNear.z);
        if (t < 0.0) discard;
        vec3 p = vNear + t * (vFar - vNear);
        vec4 clip = uViewProj * vec4(p, 1.0);
        gl_FragDepth = (clip.z / clip.w) * 0.5 + 0.5;
        float dist = length(p - uCam);
        float fade = 1.0 - smoothstep(60.0, 420.0, dist);
        // Linear-space colours; the background is #2b2d30 (linear ~0.025).
        float minor = grid(p.xy, uMinor, 1.0) * 0.30;
        float major = grid(p.xy, 1.0, 1.0) * 0.62;
        float big = grid(p.xy, 10.0, 1.25) * 0.78;
        float a = max(max(minor, major), big) * fade;
        vec3 col = vec3(0.095);
        vec2 dAxis = max(fwidth(p.xy), vec2(1e-6));
        float ax = (1.0 - min(abs(p.y) / (dAxis.y * 1.5), 1.0)) * fade;
        float ay = (1.0 - min(abs(p.x) / (dAxis.x * 1.5), 1.0)) * fade;
        if (ax > 0.01) { col = mix(col, vec3(0.42, 0.045, 0.035), ax); a = max(a, ax * 0.9); }
        if (ay > 0.01) { col = mix(col, vec3(0.13, 0.36, 0.035), ay); a = max(a, ay * 0.9); }
        if (a < 0.003) discard;
        gl_FragColor = vec4(col, a);
        #include <colorspace_fragment>
      }`,
  });
}
