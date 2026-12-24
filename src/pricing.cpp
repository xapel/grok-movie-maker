#include "pricing.h"

#include <QtMath>
#include <algorithm>

namespace {

// docs.grok.com video overview and model pages, December 2026.
// Output is per generated second. Extension also bills the source video at
// $0.01 per second. Image input is $0.002 on grok-imagine-video and $0.01
// per image on grok-imagine-video-1.5, so a start-and-end clip pays for two
// images. The lite model page lists only the per-second output price, so its
// estimate adds no separate image fee. Pinning a last frame makes the request
// reference-to-video, which renders at 720p at most.
double outputRate(const QString &model, const QString &resolution) {
    if (model == QLatin1String("grok-imagine-video"))
        return resolution == QLatin1String("480p") ? 0.05 : 0.07;
    if (model == QLatin1String("grok-imagine-video-1.5")) {
        if (resolution == QLatin1String("480p"))
            return 0.08;
        if (resolution == QLatin1String("1080p"))
            return 0.25;
        return 0.14;
    }
    if (resolution == QLatin1String("480p"))
        return 0.02;
    if (resolution == QLatin1String("1080p"))
        return 0.14;
    return 0.03;
}

QString cappedVideoResolution(ResolutionTier tier) {
    return tier == ResolutionTier::P480 ? QStringLiteral("480p") : QStringLiteral("720p");
}

Quote imageQuote(const QString &id, const QString &model, double imageFee, ResolutionTier tier, int addedSeconds,
                  bool capAt720) {
    Quote quote;
    quote.id = id;
    quote.model = model;
    quote.addedSeconds = addedSeconds;
    quote.available = addedSeconds >= 1 && addedSeconds <= 15;
    if (!quote.available)
        quote.reason = QStringLiteral("range");
    const bool capped = capAt720 && tier == ResolutionTier::P1080;
    quote.apiResolution = capped ? QStringLiteral("720p") : tierName(tier);
    quote.scales = capped;
    quote.estimateUsd = imageFee + addedSeconds * outputRate(model, quote.apiResolution);
    return quote;
}

} // namespace

ResolutionTier tierFromName(const QString &name) {
    if (name == QLatin1String("480p"))
        return ResolutionTier::P480;
    if (name == QLatin1String("1080p"))
        return ResolutionTier::P1080;
    return ResolutionTier::P720;
}

QString tierName(ResolutionTier tier) {
    return QStringLiteral("%1p").arg(int(tier));
}

// The tier is the short side. 16:9 at 720p is 1280×720, 9:16 is 720×1280.
// H.264 wants even dimensions, so an odd side is rounded up.
FrameSize projectFrame(ResolutionTier tier, int sourceWidth, int sourceHeight) {
    FrameSize frame;
    if (sourceWidth < 1 || sourceHeight < 1)
        return frame;
    const int shortSide = int(tier);
    if (sourceWidth >= sourceHeight) {
        frame.height = shortSide;
        frame.width = qRound(double(sourceWidth) / sourceHeight * frame.height);
    } else {
        frame.width = shortSide;
        frame.height = qRound(double(sourceHeight) / sourceWidth * frame.width);
    }
    if (frame.width % 2)
        ++frame.width;
    if (frame.height % 2)
        ++frame.height;
    return frame;
}

QList<Quote> quotesFor(const QuoteContext &context) {
    Quote extend;
    extend.id = QStringLiteral("extend");
    extend.model = QStringLiteral("grok-imagine-video");
    extend.addedSeconds = context.addedSeconds;
    extend.inputVideoSeconds = 2;
    extend.apiResolution = cappedVideoResolution(context.tier);
    extend.scales = context.tier == ResolutionTier::P1080;
    const bool inRange = context.addedSeconds >= 2 && context.addedSeconds <= 10;
    const bool longEnough = !context.hasMaster || context.masterSeconds >= 1.95;
    extend.available = inRange && longEnough;
    if (!inRange)
        extend.reason = QStringLiteral("range");
    else if (!longEnough)
        extend.reason = QStringLiteral("short");
    if (extend.available || extend.reason == QLatin1String("short"))
        extend.estimateUsd = extend.inputVideoSeconds * 0.01
            + context.addedSeconds * outputRate(extend.model, extend.apiResolution);

    return {
        extend,
        imageQuote(QStringLiteral("image-1.5"), QStringLiteral("grok-imagine-video-1.5"), 0.01, context.tier,
                   context.addedSeconds, false),
        imageQuote(QStringLiteral("span"), QStringLiteral("grok-imagine-video-1.5"), 0.02, context.tier,
                   context.addedSeconds, true),
        imageQuote(QStringLiteral("image-lite"), QStringLiteral("grok-imagine-video-1.5-lite"), 0, context.tier,
                   context.addedSeconds, false),
        imageQuote(QStringLiteral("image"), QStringLiteral("grok-imagine-video"), 0.002, context.tier,
                   context.addedSeconds, true),
    };
}

AudioOverrun soundtrackOverrun(double masterSeconds, double addSeconds, double soundtrackSeconds) {
    AudioOverrun overrun;
    if (soundtrackSeconds <= 0)
        return overrun;
    const double end = std::max(0.0, masterSeconds) + std::max(0.0, addSeconds);
    if (end > soundtrackSeconds + 0.05) {
        overrun.active = true;
        overrun.pastSeconds = end - soundtrackSeconds;
    }
    return overrun;
}
