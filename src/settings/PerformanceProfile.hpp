#pragma once
#include <QString>

namespace dr {
enum class PerformanceProfile { Economy, Balanced, Adaptive };

inline PerformanceProfile performanceProfile(const QString& preset)
{
    if (preset == "economy") return PerformanceProfile::Economy;
    if (preset == "adaptive") return PerformanceProfile::Adaptive;
    return PerformanceProfile::Balanced;
}

inline QString profileName(PerformanceProfile profile)
{
    switch (profile) {
    case PerformanceProfile::Economy: return QStringLiteral("economy");
    case PerformanceProfile::Adaptive: return QStringLiteral("adaptive");
    default: return QStringLiteral("balanced");
    }
}
} // namespace dr
