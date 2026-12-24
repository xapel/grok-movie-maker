#pragma once

#include <QList>
#include <QString>

// Published Grok Imagine video rates used to estimate a segment before the
// call. The response's usage field is the amount actually charged.
enum class ResolutionTier { P480 = 480, P720 = 720, P1080 = 1080 };

struct FrameSize {
    int width = 0;
    int height = 0;
};

struct Quote {
    QString id;
    QString model;
    bool available = false;
    // Empty, "range", or "short". The window translates it.
    QString reason;
    double estimateUsd = 0;
    bool scales = false;
    QString apiResolution;
    int addedSeconds = 0;
    double inputVideoSeconds = 0;
};

struct QuoteContext {
    ResolutionTier tier = ResolutionTier::P720;
    int addedSeconds = 6;
    bool hasMaster = false;
    double masterSeconds = 0;
};

struct AudioOverrun {
    bool active = false;
    double pastSeconds = 0;
};

ResolutionTier tierFromName(const QString &name);
QString tierName(ResolutionTier tier);
FrameSize projectFrame(ResolutionTier tier, int sourceWidth, int sourceHeight);
QList<Quote> quotesFor(const QuoteContext &context);
AudioOverrun soundtrackOverrun(double masterSeconds, double addSeconds, double soundtrackSeconds);
