const radians = degrees => degrees * Math.PI / 180;

function multiply(left, right) {
  const result = Array(16).fill(0);
  for (let column = 0; column < 4; column++) {
    for (let row = 0; row < 4; row++) {
      for (let index = 0; index < 4; index++) {
        result[column * 4 + row] += left[index * 4 + row] * right[column * 4 + index];
      }
    }
  }
  return result;
}

export function matrixOf(transform) {
  const [x, y, z] = transform.position;
  const [rx, ry, rz] = transform.rotation.map(radians);
  const [sx, sy, sz] = transform.scale;
  const translation = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1];
  const rotateX = [1, 0, 0, 0, 0, Math.cos(rx), Math.sin(rx), 0,
    0, -Math.sin(rx), Math.cos(rx), 0, 0, 0, 0, 1];
  const rotateY = [Math.cos(ry), 0, -Math.sin(ry), 0, 0, 1, 0, 0,
    Math.sin(ry), 0, Math.cos(ry), 0, 0, 0, 0, 1];
  const rotateZ = [Math.cos(rz), Math.sin(rz), 0, 0, -Math.sin(rz), Math.cos(rz), 0, 0,
    0, 0, 1, 0, 0, 0, 0, 1];
  const scale = [sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, sz, 0, 0, 0, 0, 1];
  return multiply(multiply(multiply(multiply(translation, rotateX), rotateY), rotateZ), scale);
}

export function toWorld(object, point) {
  const matrix = matrixOf(object.transform);
  return [0, 1, 2].map(row => matrix[row] * point[0] + matrix[row + 4] * point[1] +
    matrix[row + 8] * point[2] + matrix[row + 12]);
}

export function toLocal(object, point) {
  const matrix = matrixOf(object.transform);
  const x = point[0] - matrix[12], y = point[1] - matrix[13], z = point[2] - matrix[14];
  const a = matrix[0], b = matrix[4], c = matrix[8];
  const d = matrix[1], e = matrix[5], f = matrix[9];
  const g = matrix[2], h = matrix[6], i = matrix[10];
  const determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
  return [((e * i - f * h) * x + (c * h - b * i) * y + (b * f - c * e) * z) / determinant,
    ((f * g - d * i) * x + (a * i - c * g) * y + (c * d - a * f) * z) / determinant,
    ((d * h - e * g) * x + (b * g - a * h) * y + (a * e - b * d) * z) / determinant];
}

export function worldMesh(object) {
  return { vertices: object.mesh.vertices.map(point => toWorld(object, point)), faces: object.mesh.faces };
}
