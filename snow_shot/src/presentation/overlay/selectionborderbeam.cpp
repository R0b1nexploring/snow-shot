#include "snow_shot/presentation/selectionborderbeam.h"

#include <QBrush>
#include <QPainter>
#include <QPen>
#include <QRadialGradient>
#include <QtGlobal>

#include <algorithm>
#include <cmath>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <qt_windows.h>
#endif

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;
constexpr double kMaxFrameDtSec = 0.05;
constexpr double kMinSubpathLength = 1.0;
constexpr double kSeamJoinTolerancePx = 2.0;
constexpr double kMinDecayThreshold = 0.002;

double wrapDistance(double dist, double totalLen) {
    if (totalLen <= 0.0 || !std::isfinite(dist)) {
        return 0.0;
    }
    double wrapped = std::fmod(dist, totalLen);
    if (wrapped < 0.0) {
        wrapped += totalLen;
    }
    return std::clamp(wrapped, 0.0, totalLen);
}

QPointF samplePointAtDistance(const QPainterPath& path, double totalLen, double dist) {
    const double clampedDist = std::clamp(dist, 0.0, totalLen);
    const qreal percent =
        std::clamp(path.percentAtLength(static_cast<qreal>(clampedDist)), qreal(0.0), qreal(1.0));
    return path.pointAtPercent(percent);
}

QColor lerpColor(const QColor& a, const QColor& b, double t) {
    const double clamped = std::clamp(t, 0.0, 1.0);
    const auto lerpChannel = [clamped](int c0, int c1) -> int {
        const double value =
            static_cast<double>(c0) + (static_cast<double>(c1) - static_cast<double>(c0)) * clamped;
        return std::clamp(static_cast<int>(std::lround(value)), 0, 255);
    };
    return QColor(lerpChannel(a.red(), b.red()), lerpChannel(a.green(), b.green()),
                  lerpChannel(a.blue(), b.blue()), lerpChannel(a.alpha(), b.alpha()));
}

QColor withAlphaScale(QColor color, double alphaScale) {
    const double clamped = std::clamp(alphaScale, 0.0, 1.0);
    color.setAlpha(std::clamp(static_cast<int>(std::lround(clamped * 255.0)), 0, 255));
    return color;
}

QColor shiftedColor(const QColor& base, double elapsedSec, double cycleSpeedDegPerSec) {
    if (cycleSpeedDegPerSec == 0.0 || !base.isValid()) {
        return base;
    }
    int h = 0;
    int s = 0;
    int v = 0;
    int a = 255;
    base.getHsv(&h, &s, &v, &a);
    if (h < 0) {
        return base;
    }
    const double shifted =
        std::fmod(static_cast<double>(h) + elapsedSec * cycleSpeedDegPerSec, 360.0);
    const double positive = shifted < 0.0 ? shifted + 360.0 : shifted;
    const int wrappedHue = static_cast<int>(std::lround(positive)) % 360;
    return QColor::fromHsv(wrappedHue, s, v, a);
}

struct HeadFrame {
    QPointF position;
    QPointF tangent;
    QPointF outwardNormal;
};

HeadFrame computeHeadFrame(const QPainterPath& fullSelectionPath, const QPainterPath& subpath,
                           double totalLen, double headDist) {
    const QPointF pos = samplePointAtDistance(subpath, totalLen, headDist);
    const double eps = std::clamp(totalLen * 0.004, 0.25, 1.5);
    const QPointF pBehind =
        samplePointAtDistance(subpath, totalLen, wrapDistance(headDist - eps, totalLen));
    const QPointF pAhead =
        samplePointAtDistance(subpath, totalLen, wrapDistance(headDist + eps, totalLen));

    double tx = static_cast<double>(pAhead.x() - pBehind.x());
    double ty = static_cast<double>(pAhead.y() - pBehind.y());
    const double tLen = std::hypot(tx, ty);
    if (tLen > 1.0e-4) {
        tx /= tLen;
        ty /= tLen;
    } else {
        tx = 1.0;
        ty = 0.0;
    }

    double nx = -ty;
    double ny = tx;
    const QPointF probePos(pos.x() + static_cast<qreal>(nx * 2.0),
                           pos.y() + static_cast<qreal>(ny * 2.0));
    if (fullSelectionPath.contains(probePos)) {
        const QPointF probeNeg(pos.x() - static_cast<qreal>(nx * 2.0),
                               pos.y() - static_cast<qreal>(ny * 2.0));
        if (!fullSelectionPath.contains(probeNeg)) {
            nx = -nx;
            ny = -ny;
        }
    }

    return HeadFrame{
        pos,
        QPointF(static_cast<qreal>(tx), static_cast<qreal>(ty)),
        QPointF(static_cast<qreal>(nx), static_cast<qreal>(ny)),
    };
}

QPainterPath buildUnitPetalPath() {
    QPainterPath petal;
    petal.moveTo(qreal(-1.0), qreal(0.0));
    petal.cubicTo(qreal(-0.55), qreal(-0.68), qreal(0.45), qreal(-0.58), qreal(1.0), qreal(0.0));
    petal.cubicTo(qreal(0.45), qreal(0.58), qreal(-0.55), qreal(0.68), qreal(-1.0), qreal(0.0));
    petal.closeSubpath();
    return petal;
}

template <std::size_t Capacity>
void appendAdaptivePoints(const QPainterPath& subpath, double totalLen, double d0,
                          const QPointF& p0, double d1, const QPointF& p1, int depth,
                          std::array<QPointF, Capacity>& points, int& count) {
    constexpr int kMaxDepth = 5;
    constexpr double kFlatnessSq = 0.20 * 0.20;
    const double span = d1 - d0;
    if (depth < kMaxDepth && span > 1.0 &&
        static_cast<std::size_t>(count) + 2U < Capacity) {
        const double dMid = 0.5 * (d0 + d1);
        const QPointF pMid = samplePointAtDistance(subpath, totalLen, dMid);
        const double dx = static_cast<double>(p1.x() - p0.x());
        const double dy = static_cast<double>(p1.y() - p0.y());
        const double chordLenSq = dx * dx + dy * dy;
        bool needsSplit = false;
        if (span > 0.15) {
            const double minChord = span - 0.15;
            if (chordLenSq < minChord * minChord) {
                needsSplit = true;
            }
        }
        if (!needsSplit) {
            if (chordLenSq <= 1.0e-9) {
                const double mx = static_cast<double>(pMid.x() - p0.x());
                const double my = static_cast<double>(pMid.y() - p0.y());
                needsSplit = (mx * mx + my * my) > kFlatnessSq;
            } else {
                const double relX = static_cast<double>(pMid.x() - p0.x());
                const double relY = static_cast<double>(pMid.y() - p0.y());
                const double cross = relX * dy - relY * dx;
                const double perpDistSq = (cross * cross) / chordLenSq;
                const double dot = relX * dx + relY * dy;
                needsSplit = (perpDistSq > kFlatnessSq) || (dot < 0.0) || (dot > chordLenSq);
            }
        }
        if (needsSplit) {
            appendAdaptivePoints(subpath, totalLen, d0, p0, dMid, pMid, depth + 1, points, count);
            appendAdaptivePoints(subpath, totalLen, dMid, pMid, d1, p1, depth + 1, points, count);
            return;
        }
    }
    if (static_cast<std::size_t>(count) < Capacity) {
        points[static_cast<std::size_t>(count)] = p1;
        ++count;
    }
}

} // namespace

SelectionBorderBeamEffect::SelectionBorderBeamEffect(const SelectionBorderBeamConfig& config)
    : m_config(config), m_unitPetalPath(buildUnitPetalPath()) {
    m_config.particleMax = std::min(m_config.particleMax, kParticleCapacity);
}

void SelectionBorderBeamEffect::setConfig(const SelectionBorderBeamConfig& config) {
    m_config = config;
    m_config.particleMax = std::min(m_config.particleMax, kParticleCapacity);
}

bool SelectionBorderBeamEffect::isReducedMotionOrRemoteSession() {
#if defined(Q_OS_WIN)
    if (GetSystemMetrics(SM_REMOTESESSION) != 0) {
        return true;
    }
    BOOL clientAreaAnimation = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0U, &clientAreaAnimation, 0U) != FALSE &&
        clientAreaAnimation == FALSE) {
        return true;
    }
    return false;
#else
    return false;
#endif
}

int SelectionBorderBeamEffect::outerDamageMarginPx() const noexcept {
    const double glow = std::max(0.0, m_config.glowRadius);
    return static_cast<int>(std::ceil(glow)) + kParticleDriftMarginPx;
}

void SelectionBorderBeamEffect::reset() {
    clearParticles();
    m_distancePx = 0.0;
    m_elapsedSec = 0.0;
    m_emitHeadCursor = 0;
    m_cachedSourcePath = {};
    m_cachedSubpaths.clear();
}

void SelectionBorderBeamEffect::clearParticles() noexcept {
    for (PetalParticle& particle : m_particles) {
        particle.active = false;
    }
    m_nextParticleSlot = 0;
    m_emitAccumulator = 0.0;
}

double SelectionBorderBeamEffect::nextRandomUnit() noexcept {
    // SplitMix64 step -> [0.0, 1.0)
    m_rngState += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = m_rngState;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31U);
    constexpr double kInvTwoPow53 = 1.0 / 9007199254740992.0;
    return static_cast<double>(z >> 11U) * kInvTwoPow53;
}

void SelectionBorderBeamEffect::ensureSubpaths(const QPainterPath& selectionPath) {
    if (selectionPath == m_cachedSourcePath && !m_cachedSubpaths.empty()) {
        return;
    }
    m_cachedSourcePath = selectionPath;
    m_cachedSubpaths.clear();

    const int elementCount = selectionPath.elementCount();
    if (elementCount < 2) {
        return;
    }

    QPainterPath current;
    bool hasCurrent = false;
    const auto flushCurrent = [&]() {
        if (!hasCurrent) {
            return;
        }
        const double len = static_cast<double>(current.length());
        if (std::isfinite(len) && len >= kMinSubpathLength) {
            m_cachedSubpaths.push_back(CachedSubpath{current, len});
        }
        current = {};
        hasCurrent = false;
    };

    for (int i = 0; i < elementCount; ++i) {
        const QPainterPath::Element el = selectionPath.elementAt(i);
        if (el.type == QPainterPath::MoveToElement) {
            flushCurrent();
            current.moveTo(el.x, el.y);
            hasCurrent = true;
        } else if (el.type == QPainterPath::LineToElement) {
            if (!hasCurrent) {
                current.moveTo(el.x, el.y);
                hasCurrent = true;
            } else {
                current.lineTo(el.x, el.y);
            }
        } else if (el.type == QPainterPath::CurveToElement && i + 2 < elementCount) {
            const QPainterPath::Element c2 = selectionPath.elementAt(i + 1);
            const QPainterPath::Element end = selectionPath.elementAt(i + 2);
            if (hasCurrent) {
                current.cubicTo(el.x, el.y, c2.x, c2.y, end.x, end.y);
            }
            i += 2;
        }
    }
    flushCurrent();
}

void SelectionBorderBeamEffect::spawnPetal(const QPointF& headPos, const QPointF& tangent,
                                           const QPointF& outwardNormal) {
    const std::size_t capacity = std::min(m_config.particleMax, kParticleCapacity);
    if (capacity == 0U) {
        return;
    }

    std::size_t slot = m_nextParticleSlot % capacity;
    for (std::size_t probe = 0; probe < capacity; ++probe) {
        const std::size_t candidate = (m_nextParticleSlot + probe) % capacity;
        if (!m_particles[candidate].active) {
            slot = candidate;
            break;
        }
    }
    m_nextParticleSlot = (slot + 1U) % capacity;

    const double nx = static_cast<double>(outwardNormal.x());
    const double ny = static_cast<double>(outwardNormal.y());
    const double tx = static_cast<double>(tangent.x());
    const double ty = static_cast<double>(tangent.y());

    const double spawnOffset = 1.5 + nextRandomUnit() * 2.2;
    const double jitterAlongTangent = (nextRandomUnit() - 0.5) * 3.0;
    const double outwardSpeed = 26.0 + nextRandomUnit() * 30.0;
    const double wakeSpeed = 6.0 + nextRandomUnit() * 18.0;
    const double lateralSpread = (nextRandomUnit() - 0.5) * 14.0;
    const double baseLifeSec = std::max(0.05, m_config.particleLifeMs * 0.001);

    PetalParticle& p = m_particles[slot];
    p.x = static_cast<double>(headPos.x()) + nx * spawnOffset + tx * jitterAlongTangent;
    p.y = static_cast<double>(headPos.y()) + ny * spawnOffset + ty * jitterAlongTangent;
    p.vx = nx * outwardSpeed - tx * wakeSpeed + tx * lateralSpread;
    p.vy = ny * outwardSpeed - ty * wakeSpeed + ty * lateralSpread;
    p.ageSec = 0.0;
    p.lifeSec = baseLifeSec * (0.76 + nextRandomUnit() * 0.24);
    p.size = 3.2 + nextRandomUnit() * 2.8;
    p.aspect = 0.44 + nextRandomUnit() * 0.24;
    p.rotationRad = std::atan2(p.vy, p.vx) + (nextRandomUnit() - 0.5) * 0.8;
    p.angularVelRad = (nextRandomUnit() - 0.5) * 7.2;
    p.colorMix = nextRandomUnit() * 0.72;
    p.active = true;
}

void SelectionBorderBeamEffect::advance(double dtSec, const QPainterPath& selectionPath) {
    const double dt = std::clamp(dtSec, 0.0, kMaxFrameDtSec);
    if (dt <= 0.0 || selectionPath.isEmpty()) {
        return;
    }

    ensureSubpaths(selectionPath);
    if (m_cachedSubpaths.empty()) {
        clearParticles();
        return;
    }

    m_elapsedSec += dt;
    m_distancePx += m_config.speedPxPerSec * dt;
    if (m_cachedSubpaths.size() == 1U) {
        m_distancePx = wrapDistance(m_distancePx, m_cachedSubpaths[0].length);
    } else if (m_distancePx > 1.0e9 || !std::isfinite(m_distancePx)) {
        m_distancePx = std::fmod(m_distancePx, 1.0e6);
    }

    // Keep particles strictly bounded within the narrow outer repaint margin so
    // rapid drags/teleports never strand particles outside the damage band.
    const double allowedMargin = std::max(8.0, static_cast<double>(outerDamageMarginPx()) - 7.0);
    const QRectF allowedBounds =
        selectionPath.boundingRect().adjusted(-allowedMargin, -allowedMargin, allowedMargin,
                                              allowedMargin);
    const double drag = std::exp(-2.0 * dt);
    const std::size_t capacity = std::min(m_config.particleMax, kParticleCapacity);
    for (std::size_t i = 0; i < capacity; ++i) {
        PetalParticle& p = m_particles[i];
        if (!p.active) {
            continue;
        }
        p.ageSec += dt;
        if (p.ageSec >= p.lifeSec) {
            p.active = false;
            continue;
        }
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.vx *= drag;
        p.vy = p.vy * drag + 14.0 * dt;
        p.rotationRad += p.angularVelRad * dt;
        if (!allowedBounds.contains(QPointF(static_cast<qreal>(p.x), static_cast<qreal>(p.y)))) {
            p.active = false;
        }
    }

    if (!m_config.particlesEnabled || m_config.particleRate <= 0.0 || capacity == 0U) {
        return;
    }

    const std::size_t headCount = static_cast<std::size_t>(std::max(1, m_config.heads));
    const std::size_t totalEmitters = m_cachedSubpaths.size() * headCount;
    if (totalEmitters == 0U) {
        return;
    }

    m_emitAccumulator = std::min(m_emitAccumulator + m_config.particleRate * dt, 16.0);
    while (m_emitAccumulator >= 1.0) {
        m_emitAccumulator -= 1.0;
        const std::size_t emitterIndex = m_emitHeadCursor % totalEmitters;
        m_emitHeadCursor = (m_emitHeadCursor + 1U) % totalEmitters;

        const std::size_t subpathIndex = emitterIndex / headCount;
        const std::size_t headIndex = emitterIndex % headCount;
        const CachedSubpath& subpath = m_cachedSubpaths[subpathIndex];
        const double headOffset =
            (subpath.length * static_cast<double>(headIndex)) / static_cast<double>(headCount);
        const double headDist = wrapDistance(m_distancePx + headOffset, subpath.length);
        const HeadFrame frame =
            computeHeadFrame(selectionPath, subpath.path, subpath.length, headDist);
        spawnPetal(frame.position, frame.tangent, frame.outwardNormal);
    }
}

void SelectionBorderBeamEffect::sampleMonotonicArc(const QPainterPath& subpath, double totalLen,
                                                   double distA, double distB, SampledSpan& outSpan,
                                                   bool appendToExisting) const {
    const double a = std::clamp(distA, 0.0, totalLen);
    const double b = std::clamp(distB, 0.0, totalLen);
    if (b - a <= 1.0e-5) {
        return;
    }

    const QPointF p0 = samplePointAtDistance(subpath, totalLen, a);
    const QPointF p1 = samplePointAtDistance(subpath, totalLen, b);
    if (!appendToExisting || outSpan.pointCount == 0) {
        outSpan.points[0] = p0;
        outSpan.pointCount = 1;
    }
    appendAdaptivePoints(subpath, totalLen, a, p0, b, p1, 0, outSpan.points, outSpan.pointCount);
}

void SelectionBorderBeamEffect::renderSubpathBeam(QPainter& painter,
                                                  const QPainterPath& fullSelectionPath,
                                                  const CachedSubpath& subpath,
                                                  const QColor& fromColor, const QColor& toColor) {
    const double totalLen = subpath.length;
    if (totalLen < kMinSubpathLength) {
        return;
    }

    const int headCount = std::max(1, m_config.heads);
    const double beamLen = std::min(totalLen, std::max(12.0, totalLen * m_config.beamFraction));
    const double segLen = beamLen / static_cast<double>(kBeamSegments);
    const int bloomCount = std::max(0, m_config.bloomLayers);
    const QColor warmHighlight(255, 242, 222);

    for (int headIdx = 0; headIdx < headCount; ++headIdx) {
        const double headOffset =
            (totalLen * static_cast<double>(headIdx)) / static_cast<double>(headCount);
        const double headDist = wrapDistance(m_distancePx + headOffset, totalLen);

        std::size_t spanCount = 0;
        for (int seg = 0; seg < kBeamSegments; ++seg) {
            const double t0 = static_cast<double>(seg) / static_cast<double>(kBeamSegments);
            const double t1 = static_cast<double>(seg + 1) / static_cast<double>(kBeamSegments);
            const double tMid = 0.5 * (t0 + t1);
            const double decay = std::pow(tMid, m_config.trailDecay);
            if (decay < kMinDecayThreshold) {
                continue;
            }

            const QColor segColor = lerpColor(toColor, fromColor, tMid);
            const double raw0 = headDist - beamLen * (1.0 - t0);
            const double raw1 = headDist - beamLen * (1.0 - t1);
            const double d0 = wrapDistance(raw0, totalLen);
            const double d1 = wrapDistance(raw1, totalLen);

            if (d0 <= d1) {
                if (d1 - d0 <= 1.0e-5 || spanCount >= m_spanScratch.size()) {
                    continue;
                }
                SampledSpan& span = m_spanScratch[spanCount];
                span.pointCount = 0;
                span.tMid = tMid;
                span.decay = decay;
                span.color = segColor;
                sampleMonotonicArc(subpath.path, totalLen, d0, d1, span, false);
                if (span.pointCount >= 2) {
                    ++spanCount;
                }
            } else {
                // Seam wrap-around across totalLen -> 0.0: never draw a stray chord across the
                // selection. Join across the seam only if the subpath is closed at the seam.
                const bool hasPartA = (totalLen - d0) > 1.0e-5;
                const bool hasPartB = d1 > 1.0e-5;
                if (hasPartA && hasPartB) {
                    const QPointF pEndA = samplePointAtDistance(subpath.path, totalLen, totalLen);
                    const QPointF pStartB = samplePointAtDistance(subpath.path, totalLen, 0.0);
                    const double seamGap = std::hypot(static_cast<double>(pStartB.x() - pEndA.x()),
                                                      static_cast<double>(pStartB.y() - pEndA.y()));
                    if (seamGap <= kSeamJoinTolerancePx && spanCount < m_spanScratch.size()) {
                        SampledSpan& span = m_spanScratch[spanCount];
                        span.pointCount = 0;
                        span.tMid = tMid;
                        span.decay = decay;
                        span.color = segColor;
                        sampleMonotonicArc(subpath.path, totalLen, d0, totalLen, span, false);
                        sampleMonotonicArc(subpath.path, totalLen, 0.0, d1, span, true);
                        if (span.pointCount >= 2) {
                            ++spanCount;
                        }
                    } else {
                        if (spanCount < m_spanScratch.size()) {
                            SampledSpan& spanA = m_spanScratch[spanCount];
                            spanA.pointCount = 0;
                            spanA.tMid = tMid;
                            spanA.decay = decay;
                            spanA.color = segColor;
                            sampleMonotonicArc(subpath.path, totalLen, d0, totalLen, spanA, false);
                            if (spanA.pointCount >= 2) {
                                ++spanCount;
                            }
                        }
                        if (spanCount < m_spanScratch.size()) {
                            SampledSpan& spanB = m_spanScratch[spanCount];
                            spanB.pointCount = 0;
                            spanB.tMid = tMid;
                            spanB.decay = decay;
                            spanB.color = segColor;
                            sampleMonotonicArc(subpath.path, totalLen, 0.0, d1, spanB, false);
                            if (spanB.pointCount >= 2) {
                                ++spanCount;
                            }
                        }
                    }
                } else if (hasPartA && spanCount < m_spanScratch.size()) {
                    SampledSpan& span = m_spanScratch[spanCount];
                    span.pointCount = 0;
                    span.tMid = tMid;
                    span.decay = decay;
                    span.color = segColor;
                    sampleMonotonicArc(subpath.path, totalLen, d0, totalLen, span, false);
                    if (span.pointCount >= 2) {
                        ++spanCount;
                    }
                } else if (hasPartB && spanCount < m_spanScratch.size()) {
                    SampledSpan& span = m_spanScratch[spanCount];
                    span.pointCount = 0;
                    span.tMid = tMid;
                    span.decay = decay;
                    span.color = segColor;
                    sampleMonotonicArc(subpath.path, totalLen, 0.0, d1, span, false);
                    if (span.pointCount >= 2) {
                        ++spanCount;
                    }
                }
            }
        }

        if (spanCount == 0U) {
            continue;
        }

        painter.setBrush(Qt::NoBrush);

        // Pass 1..bloomLayers: stacked outer fake-bloom passes (wide low-alpha -> tight halo).
        for (int layer = bloomCount; layer >= 1; --layer) {
            const double frac = static_cast<double>(layer) / static_cast<double>(bloomCount);
            const double spread = std::pow(frac, 1.45);
            const double outwardWidth = m_config.strokeWidth + m_config.glowRadius * spread;
            const double penWidth = outwardWidth * 2.0;
            const double layerBaseAlpha = std::clamp(0.055 * std::pow(1.0 / frac, 1.18), 0.01, 0.45);
            const double overlapComp =
                std::clamp(1.0 + (penWidth * 0.35) / std::max(2.0, segLen), 1.0, 8.0);

            QPen bloomPen;
            bloomPen.setWidthF(static_cast<qreal>(penWidth));
            bloomPen.setCapStyle(Qt::RoundCap);
            bloomPen.setJoinStyle(Qt::RoundJoin);

            for (std::size_t idx = 0; idx < spanCount; ++idx) {
                const SampledSpan& span = m_spanScratch[idx];
                const double alpha = (layerBaseAlpha * span.decay) / overlapComp;
                if (alpha < 0.003) {
                    continue;
                }
                const QColor glowTint = lerpColor(span.color, toColor, 0.18);
                bloomPen.setColor(withAlphaScale(glowTint, alpha));
                painter.setPen(bloomPen);
                painter.drawPolyline(span.points.data(), span.pointCount);
            }
        }

        // Core pass: crisp bright stroke on top of bloom layers.
        {
            QPen corePen;
            corePen.setWidthF(static_cast<qreal>(std::max(1.0, m_config.strokeWidth) * 2.0));
            corePen.setCapStyle(Qt::RoundCap);
            corePen.setJoinStyle(Qt::RoundJoin);

            for (std::size_t idx = 0; idx < spanCount; ++idx) {
                const SampledSpan& span = m_spanScratch[idx];
                const double headBoost =
                    span.tMid > 0.84 ? std::clamp((span.tMid - 0.84) / 0.16, 0.0, 1.0) : 0.0;
                const QColor coreColor = lerpColor(span.color, warmHighlight, headBoost * 0.45);
                corePen.setColor(withAlphaScale(coreColor, 0.95 * span.decay));
                painter.setPen(corePen);
                painter.drawPolyline(span.points.data(), span.pointCount);
            }
        }

        // Specular head highlight orb at t = 1.0, strictly clipped to exterior.
        {
            const HeadFrame frame =
                computeHeadFrame(fullSelectionPath, subpath.path, totalLen, headDist);
            const QPointF orbCenter(
                frame.position.x() + frame.outwardNormal.x() * qreal(1.2),
                frame.position.y() + frame.outwardNormal.y() * qreal(1.2));
            const double orbRadius =
                std::max({1.0, m_config.strokeWidth * 2.5, m_config.glowRadius * 0.45});
            QRadialGradient orbGrad(orbCenter, static_cast<qreal>(orbRadius));
            orbGrad.setColorAt(qreal(0.0),
                               withAlphaScale(lerpColor(fromColor, warmHighlight, 0.72), 0.92));
            orbGrad.setColorAt(qreal(0.36),
                               withAlphaScale(lerpColor(fromColor, toColor, 0.30), 0.52));
            orbGrad.setColorAt(qreal(1.0), withAlphaScale(toColor, 0.0));
            painter.setPen(Qt::NoPen);
            painter.setBrush(QBrush(orbGrad));
            painter.drawEllipse(orbCenter, static_cast<qreal>(orbRadius),
                                static_cast<qreal>(orbRadius));
        }
    }
}

void SelectionBorderBeamEffect::renderParticles(QPainter& painter, const QColor& fromColor,
                                                const QColor& toColor) const {
    if (m_config.particleShape != SelectionBorderBeamConfig::ParticleShape::Petal) {
        return;
    }
    const std::size_t capacity = std::min(m_config.particleMax, kParticleCapacity);
    const QColor warmHighlight(255, 240, 222);

    painter.setPen(Qt::NoPen);
    for (std::size_t i = 0; i < capacity; ++i) {
        const PetalParticle& p = m_particles[i];
        if (!p.active || p.lifeSec <= 0.0) {
            continue;
        }
        const double progress = std::clamp(p.ageSec / p.lifeSec, 0.0, 1.0);
        const double fadeIn = 0.35 + 0.65 * std::min(1.0, progress / 0.10);
        const double fadeOut = std::pow(1.0 - progress, 1.6);
        const double alpha = std::clamp(fadeIn * fadeOut * 0.90, 0.0, 1.0);
        if (alpha < 0.01) {
            continue;
        }

        const double scale = p.size * (0.72 + 0.34 * std::sin(progress * kPi));
        const QColor baseTint =
            lerpColor(fromColor, toColor, std::clamp(p.colorMix + progress * 0.35, 0.0, 1.0));
        const double sparkle = progress < 0.28 ? ((0.28 - progress) / 0.28) * 0.42 : 0.0;
        const QColor petalColor = withAlphaScale(lerpColor(baseTint, warmHighlight, sparkle), alpha);

        painter.save();
        painter.translate(static_cast<qreal>(p.x), static_cast<qreal>(p.y));
        painter.rotate(static_cast<qreal>(p.rotationRad * kRadToDeg));
        painter.scale(static_cast<qreal>(scale), static_cast<qreal>(scale * p.aspect));
        painter.setBrush(petalColor);
        painter.drawPath(m_unitPetalPath);
        painter.restore();
    }
}

void SelectionBorderBeamEffect::render(QPainter& painter, const QRect& viewportRect,
                                       const QPainterPath& selectionPath, bool staticOnly) {
    if (viewportRect.isEmpty() || selectionPath.isEmpty()) {
        return;
    }

    ensureSubpaths(selectionPath);
    if (m_cachedSubpaths.empty()) {
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);

    // Strict exterior-only clipping via Qt::OddEvenFill:
    // ZERO pixels inside selectionPath may ever be touched.
    const double pad = static_cast<double>(outerDamageMarginPx()) + 8.0;
    const QRectF outerClipBounds =
        QRectF(viewportRect).united(selectionPath.boundingRect().adjusted(-pad, -pad, pad, pad));
    QPainterPath exteriorClip;
    exteriorClip.setFillRule(Qt::OddEvenFill);
    exteriorClip.addRect(outerClipBounds);
    exteriorClip.addPath(selectionPath);
    painter.setClipPath(exteriorClip, Qt::IntersectClip);

    // Crisp 1px exterior base border: width 2.0 centered on selectionPath clips the inner 1px
    // and leaves an exact crisp 1px border right on the outside edge.
    {
        const QPen basePen(m_config.baseBorderColor, qreal(2.0), Qt::SolidLine, Qt::SquareCap,
                           Qt::MiterJoin);
        painter.setPen(basePen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(selectionPath);
    }

    if (staticOnly) {
        painter.restore();
        return;
    }

    const QColor fromColor = shiftedColor(m_config.colorFrom, m_elapsedSec, m_config.colorCycleSpeed);
    const QColor toColor = shiftedColor(m_config.colorTo, m_elapsedSec, m_config.colorCycleSpeed);

    for (const CachedSubpath& subpath : m_cachedSubpaths) {
        renderSubpathBeam(painter, selectionPath, subpath, fromColor, toColor);
    }

    if (m_config.particlesEnabled) {
        renderParticles(painter, fromColor, toColor);
    }

    painter.restore();
}
