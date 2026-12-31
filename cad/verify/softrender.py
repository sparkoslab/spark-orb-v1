"""Tiny off-screen renderer (numpy only, no window, no GPU): dense surface samples + z-buffer + Lambert shading."""
import numpy as np, trimesh, math

def view_basis(az, el):
    az, el = math.radians(az), math.radians(el)
    d = np.array([math.cos(el) * math.cos(az), math.cos(el) * math.sin(az), math.sin(el)])      # from scene toward camera
    r = np.cross([0, 0, 1.0], d); r /= np.linalg.norm(r); u = np.cross(d, r)
    return r, u, d

def render(parts, az=35, el=25, size=(900, 700), pad=0.06, bg=(14, 17, 22), n_per_mm2=None, light=(0.35, -0.5, 0.8), clip=None, seed=0, scale=None, center=None):
    """parts: list of (trimesh, rgb 0-255, alpha). clip: (normal, d) keep points with p.n <= d. Returns uint8 HxWx3 and (scale, center)."""
    r, u, d = view_basis(az, el); W, H = size
    allv = np.vstack([m.vertices for m, _, _ in parts]); px = allv @ r; py = allv @ u
    if scale is None:
        sx = (px.max() - px.min()); sy = (py.max() - py.min()); scale = min(W * (1 - 2 * pad) / sx, H * (1 - 2 * pad) / sy)
        center = ((px.max() + px.min()) / 2, (py.max() + py.min()) / 2)
    dens = n_per_mm2 or (scale * scale * 3.0)                       # about 3 samples per pixel
    img = np.zeros((H, W, 3), np.float32); img[:] = bg; zb = np.full((H, W), -1e9, np.float32)
    L = np.array(light, float); L /= np.linalg.norm(L); rng = np.random.default_rng(seed)
    layers = sorted(parts, key=lambda t: -t[2])                    # opaque first
    for m, col, alpha in layers:
        n = int(min(max(m.area * dens, 2000), 9e6))
        pts, fi = trimesh.sample.sample_surface(m, n, seed=int(rng.integers(1 << 30)))
        nr = m.face_normals[fi]
        if clip is not None:
            k = pts @ np.array(clip[0], float) <= clip[1]; pts, nr = pts[k], nr[k]
        facing = nr @ d
        lam = np.clip(np.abs(nr @ L) * 0.75 + 0.25 + 0.15 * np.clip(nr @ d, 0, 1), 0, 1.15)
        lam = np.where(facing < 0, lam * 0.55, lam)               # inside faces darker (seen through cuts)
        x = np.round((pts @ r - center[0]) * scale + W / 2).astype(int); y = np.round(H / 2 - (pts @ u - center[1]) * scale).astype(int); z = (pts @ d).astype(np.float32)
        k = (x >= 0) & (x < W) & (y >= 0) & (y < H); x, y, z, lam = x[k], y[k], z[k], lam[k]
        o = np.argsort(z); x, y, z, lam = x[o], y[o], z[o], lam[o]  # far -> near, so the nearest sample is written last
        c = np.array(col, np.float32)[None, :] * lam[:, None]
        if alpha >= 1:
            vis = z >= zb[y, x] - 1e-3
            x, y, z, c = x[vis], y[vis], z[vis], c[vis]
            img[y, x] = c; zb[y, x] = np.maximum(zb[y, x], z)
        else:
            vis = z >= zb[y, x] - 1e-3; x, y, c = x[vis], y[vis], c[vis]
            # one blend per pixel with the nearest glass sample (last write wins after sort)
            tmp = np.full((H, W, 3), -1, np.float32); tmp[y, x] = c; k2 = tmp[..., 0] >= 0
            img[k2] = img[k2] * (1 - alpha) + tmp[k2] * alpha
    return np.clip(img, 0, 255).astype(np.uint8), (scale, center)
