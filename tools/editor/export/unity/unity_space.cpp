#include "unity_space.h"

#include <array>
#include <algorithm>
#include <cmath>

namespace whiteout::flakes::tools::unity_export {

namespace {

using Mat3 = std::array<std::array<double, 3>, 3>;

// Rows of the basis: unity = kBasis * wc3.
constexpr Mat3 kBasis = {{{0, -1, 0}, {0, 0, 1}, {1, 0, 0}}};

Mat3 Mul(const Mat3& a, const Mat3& b) {
    Mat3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r[i][j] += a[i][k] * b[k][j];
    return r;
}

Mat3 Transpose(const Mat3& a) {
    Mat3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r[i][j] = a[j][i];
    return r;
}

double Det(const Mat3& a) {
    return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) -
           a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
           a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
}

Mat3 Inverse(const Mat3& a) {
    const double inv = 1.0 / Det(a);
    Mat3 r{};
    r[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) * inv;
    r[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * inv;
    r[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * inv;
    r[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) * inv;
    r[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * inv;
    r[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * inv;
    r[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) * inv;
    r[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) * inv;
    r[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) * inv;
    return r;
}

// The rotation of the polar decomposition a = R * P (Newton iteration).
Mat3 PolarRotation(Mat3 a) {
    for (int it = 0; it < 50; ++it) {
        const Mat3 invT = Transpose(Inverse(a));
        Mat3 next{};
        double delta = 0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                next[i][j] = 0.5 * (a[i][j] + invT[i][j]);
                delta = std::max(delta, std::abs(next[i][j] - a[i][j]));
            }
        a = next;
        if (delta < 1e-13) break;
    }
    return a;
}

// Hamilton quaternion of a proper rotation (column-vector convention).
Quaternion QuaternionFromRotation(const Mat3& m) {
    double x, y, z, w;
    const double tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0) {
        const double s = std::sqrt(tr + 1.0) * 2;
        w = 0.25 * s;
        x = (m[2][1] - m[1][2]) / s;
        y = (m[0][2] - m[2][0]) / s;
        z = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2;
        w = (m[2][1] - m[1][2]) / s;
        x = 0.25 * s;
        y = (m[0][1] + m[1][0]) / s;
        z = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        const double s = std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2;
        w = (m[0][2] - m[2][0]) / s;
        x = (m[0][1] + m[1][0]) / s;
        y = 0.25 * s;
        z = (m[1][2] + m[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2;
        w = (m[1][0] - m[0][1]) / s;
        x = (m[0][2] + m[2][0]) / s;
        y = (m[1][2] + m[2][1]) / s;
        z = 0.25 * s;
    }
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    const double sign = w < 0 ? -1.0 : 1.0;
    const double k = sign / n;
    return {static_cast<f32>(x * k), static_cast<f32>(y * k), static_cast<f32>(z * k),
            static_cast<f32>(w * k)};
}

using Vec3 = std::array<double, 3>;

double Dot(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec3 Column(const Mat3& a, int j) {
    return {a[0][j], a[1][j], a[2][j]};
}

// The rotation of a matrix that has lost rank (a zero scale on an axis): the
// columns that survive give the frame, a cross product completes it, so a node
// scaled to 0 on one axis keeps its rotation. No column at all gives identity.
Mat3 FrameFromColumns(const Mat3& a, double maxNorm) {
    const double tol = maxNorm * 1e-5;
    const Vec3 col[3] = {Column(a, 0), Column(a, 1), Column(a, 2)};
    int first = 0;
    for (int j = 1; j < 3; ++j)
        if (Dot(col[j], col[j]) > Dot(col[first], col[first])) first = j;
    if (maxNorm <= 0) return {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

    const double n0 = std::sqrt(Dot(col[first], col[first]));
    const Vec3 u{col[first][0] / n0, col[first][1] / n0, col[first][2] / n0};

    // The second axis: the remaining column that leans furthest off `u`.
    int second = -1;
    double best = tol;
    Vec3 v{};
    for (int j = 0; j < 3; ++j) {
        if (j == first) continue;
        const double d = Dot(col[j], u);
        const Vec3 r{col[j][0] - d * u[0], col[j][1] - d * u[1], col[j][2] - d * u[2]};
        const double n = std::sqrt(Dot(r, r));
        if (n > best) {
            best = n;
            second = j;
            v = {r[0] / n, r[1] / n, r[2] / n};
        }
    }
    if (second < 0) {
        // Rank one: any perpendicular will do.
        const int axis = std::abs(u[0]) < 0.6 ? 0 : 1;
        Vec3 e{0, 0, 0};
        e[axis] = 1;
        const Vec3 c = Cross(u, e);
        const double n = std::sqrt(Dot(c, c));
        v = {c[0] / n, c[1] / n, c[2] / n};
        second = (first + 1) % 3;
    }
    const int third = 3 - first - second;
    Vec3 w = Cross(u, v);
    // (first, second, third) is a cyclic order, or its mirror.
    if (((second - first + 3) % 3) != 1) w = {-w[0], -w[1], -w[2]};
    Mat3 r{};
    for (int i = 0; i < 3; ++i) {
        r[i][first] = u[i];
        r[i][second] = v[i];
        r[i][third] = w[i];
    }
    return r;
}

} // namespace

Vector3f ToUnityPosition(const UnitySpace& space, const Vector3f& wc3) {
    return {-wc3.y * space.unitScale, wc3.z * space.unitScale, wc3.x * space.unitScale};
}

Vector3f ToUnityDirection(const Vector3f& wc3) {
    return {-wc3.y, wc3.z, wc3.x};
}

Quaternion ToUnityRotation(const Quaternion& wc3) {
    return {wc3.y, -wc3.z, -wc3.x, wc3.w};
}

Vector3f ToUnityScale(const Vector3f& wc3) {
    return {wc3.y, wc3.z, wc3.x};
}

UnityTrs DecomposeToUnity(const UnitySpace& space, const Matrix44f& wc3Local) {
    UnityTrs out;
    out.t = ToUnityPosition(space, {wc3Local.data[3][0], wc3Local.data[3][1], wc3Local.data[3][2]});

    // Row-vector matrix: the column-vector linear part is the transpose.
    Mat3 a{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) a[i][j] = wc3Local.data[j][i];
    a = Mul(Mul(kBasis, a), Transpose(kBasis));

    double maxNorm = 0;
    for (int j = 0; j < 3; ++j) {
        const Vec3 c = Column(a, j);
        maxNorm = std::max(maxNorm, std::sqrt(Dot(c, c)));
    }
    const double det = Det(a);
    // Well-conditioned: polar decomposition. Otherwise rebuild the frame from the columns.
    const bool wellConditioned = std::abs(det) > 1e-4 * maxNorm * maxNorm * maxNorm;
    const bool flipped = wellConditioned && det < 0;
    if (flipped)
        for (int i = 0; i < 3; ++i) a[i][0] = -a[i][0];

    const Mat3 rot = wellConditioned ? PolarRotation(a) : FrameFromColumns(a, maxNorm);
    const Mat3 p = Mul(Transpose(rot), a);
    out.r = QuaternionFromRotation(rot);
    out.s = {static_cast<f32>(flipped ? -p[0][0] : p[0][0]), static_cast<f32>(p[1][1]),
             static_cast<f32>(p[2][2])};
    double off = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            if (i != j) off += p[i][j] * p[i][j];
    out.shear = static_cast<f32>(std::sqrt(off));
    return out;
}

} // namespace whiteout::flakes::tools::unity_export
