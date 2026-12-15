#ifndef SNOW_SHOT_PRESENTATION_SELECTIONBORDERBEAM_H
#define SNOW_SHOT_PRESENTATION_SELECTIONBORDERBEAM_H

#include <QColor>
#include <QPainterPath>
#include <QPointF>
#include <QRect>
#include <QRectF>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class QPainter;

struct SelectionBorderBeamConfig {
    enum class Mode {
        Beam,
    };
    enum class ParticleShape {
        Petal,
    };

    Mode mode = Mode::Beam;
    int heads = 2;
    double speedPxPerSec = 230.0;
    double beamFraction = 0.17;
    double trailDecay = 3.9;
    int bloomLayers = 4;
    double strokeWidth = 3.0;
    double glowRadius = 20.0;
    QColor colorFrom = QColor(0x7C, 0x4D, 0x13);
    QColor colorTo = QColor(0xB7, 0x9F, 0x9F);
    QColor baseBorderColor = QColor(239, 68, 68, 199); // rgba(239, 68, 68, 0.78)
    bool particlesEnabled = true;
    double particleRate = 100.0;
    std::size_t particleMax = 128;
    ParticleShape particleShape = ParticleShape::Petal;
    double particleLifeMs = 720.0;
    double colorCycleSpeed = 0.0;
};

class SelectionBorderBeamEffect final {
  public:
    static constexpr std::size_t kParticleCapacity = 128;
    static constexpr int kBeamSegments = 24;
    static constexpr int kParticleDriftMarginPx = 36;

    explicit SelectionBorderBeamEffect(const SelectionBorderBeamConfig& config = {});

    [[nodiscard]] const SelectionBorderBeamConfig& config() const noexcept {
        return m_config;
    }
    void setConfig(const SelectionBorderBeamConfig& config);

    // Returns true on Windows when inside a Remote Desktop / VDI session
    // (SM_REMOTESESSION != 0) or client-area animations are disabled
    // (SPI_GETCLIENTAREAANIMATION == FALSE).
    [[nodiscard]] static bool isReducedMotionOrRemoteSession();

    // Outward damage padding covering glowRadius + 36px particle drift margin.
    [[nodiscard]] int outerDamageMarginPx() const noexcept;

    // Resets beam phase, clears all 128 particle slots, emission accumulator, and path cache.
    void reset();

    // Clears all live particles and resets emission accumulator.
    void clearParticles() noexcept;

    // Advances beam arc-length phase and updates/emits petal particles along selectionPath.
    // dtSec is strictly clamped to [0.0, 0.05].
    void advance(double dtSec, const QPainterPath& selectionPath);

    // Renders crisp 1px exterior base border, 4-layer bloom, exponential trail, specular heads,
    // and curved petal particles strictly outside selectionPath via Qt::OddEvenFill clipping.
    // When staticOnly is true (VDI / reduced motion fallback), renders only the static 1px
    // exterior base border.
    void render(QPainter& painter, const QRect& viewportRect, const QPainterPath& selectionPath,
                bool staticOnly = false);

  private:
    struct PetalParticle {
        double x = 0.0;
        double y = 0.0;
        double vx = 0.0;
        double vy = 0.0;
        double ageSec = 0.0;
        double lifeSec = 0.72;
        double size = 4.5;
        double aspect = 0.56;
        double rotationRad = 0.0;
        double angularVelRad = 0.0;
        double colorMix = 0.0;
        bool active = false;
    };

    struct CachedSubpath {
        QPainterPath path;
        double length = 0.0;
    };

    struct SampledSpan {
        static constexpr std::size_t kMaxPoints = 65;
        std::array<QPointF, kMaxPoints> points{};
        int pointCount = 0;
        double tMid = 0.0;
        double decay = 0.0;
        QColor color;
    };

    void ensureSubpaths(const QPainterPath& selectionPath);
    void spawnPetal(const QPointF& headPos, const QPointF& tangent, const QPointF& outwardNormal);
    void sampleMonotonicArc(const QPainterPath& subpath, double totalLen, double distA,
                            double distB, SampledSpan& outSpan, bool appendToExisting) const;
    void renderSubpathBeam(QPainter& painter, const QPainterPath& fullSelectionPath,
                           const CachedSubpath& subpath, const QColor& fromColor,
                           const QColor& toColor);
    void renderParticles(QPainter& painter, const QColor& fromColor, const QColor& toColor) const;
    [[nodiscard]] double nextRandomUnit() noexcept;

    SelectionBorderBeamConfig m_config;
    QPainterPath m_unitPetalPath;
    QPainterPath m_cachedSourcePath;
    std::vector<CachedSubpath> m_cachedSubpaths;
    std::array<PetalParticle, kParticleCapacity> m_particles{};
    std::array<SampledSpan, static_cast<std::size_t>(kBeamSegments) * 2U + 4U> m_spanScratch{};
    std::size_t m_nextParticleSlot = 0;
    std::size_t m_emitHeadCursor = 0;
    double m_distancePx = 0.0;
    double m_elapsedSec = 0.0;
    double m_emitAccumulator = 0.0;
    std::uint64_t m_rngState = 0x9E3779B97F4A7C15ULL;
};

#endif // SNOW_SHOT_PRESENTATION_SELECTIONBORDERBEAM_H
