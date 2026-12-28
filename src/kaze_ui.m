// src/kaze_ui.m
// Minimal native macOS menu bar app for kaze: zen x% readout + editable CoreGraphics ramp graph.

#import <Cocoa/Cocoa.h>

#include "kaze_common.h"
#include "kaze_curve.h"
#include "kaze_smc.h"

#include <math.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

static const CGFloat kPopoverWidth  = 340.0;
static const CGFloat kPopoverHeight = 352.0;

static const CGFloat kPadLeft   = 34.0;
static const CGFloat kPadRight  = 14.0;
static const CGFloat kPadTop    = 14.0;
static const CGFloat kPadBottom = 24.0;

static const CGFloat kNodeHitRadius = 11.0;

// ---------------------------------------------------------------------------
// Config path helper (prefers canonical path; falls back to ~/.config/kaze).
// ---------------------------------------------------------------------------
static void resolve_config_path(char *out, size_t out_sz) {
    if (access(KAZE_CONFIG_DIR, W_OK) == 0) {
        snprintf(out, out_sz, "%s", KAZE_CONFIG_PATH);
        return;
    }
    const char *home = getenv("HOME");
    if (home && home[0]) {
        char dir[512];
        snprintf(dir, sizeof(dir), "%s/.config", home);
        (void)mkdir(dir, 0755);
        snprintf(dir, sizeof(dir), "%s/.config/kaze", home);
        (void)mkdir(dir, 0755);
        snprintf(out, out_sz, "%s/.config/kaze/curve.conf", home);
        return;
    }
    snprintf(out, out_sz, "%s", KAZE_CONFIG_PATH);
}

// ---------------------------------------------------------------------------
// Interactive CoreGraphics Ramp Graph View
// ---------------------------------------------------------------------------
@class KazeGraphView;

@protocol KazeGraphViewDelegate <NSObject>
- (void)graphViewDidChangeConfig:(KazeGraphView *)view;
@end

@interface KazeGraphView : NSView
@property (nonatomic, weak) id<KazeGraphViewDelegate> delegate;
@property (nonatomic, assign) kaze_config_t config;
@property (nonatomic, assign) kaze_state_t state;
@property (nonatomic, assign) double minPct;
@property (nonatomic, assign) BOOL daemonActive;
@end

@implementation KazeGraphView {
    NSInteger _dragIndex;
    NSInteger _hoverIndex;
    NSTrackingArea *_trackingArea;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        _dragIndex = -1;
        _hoverIndex = -1;
        _minPct = 20.0;
    }
    return self;
}

- (BOOL)isFlipped {
    return NO;
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_trackingArea) {
        [self removeTrackingArea:_trackingArea];
    }
    _trackingArea = [[NSTrackingArea alloc]
        initWithRect:self.bounds
             options:(NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow)
               owner:self
            userInfo:nil];
    [self addTrackingArea:_trackingArea];
}

- (CGRect)plotRect {
    CGRect b = self.bounds;
    return CGRectMake(
        kPadLeft,
        kPadBottom,
        b.size.width  - kPadLeft - kPadRight,
        b.size.height - kPadTop  - kPadBottom
    );
}

- (CGPoint)pointToViewTemp:(double)tempC pct:(double)pct {
    CGRect r = [self plotRect];
    double nx = (tempC - KAZE_GRAPH_TEMP_MIN_C) / (KAZE_GRAPH_TEMP_MAX_C - KAZE_GRAPH_TEMP_MIN_C);
    double ny = (pct - _minPct) / (100.0 - _minPct);
    if (nx < 0.0) nx = 0.0;
    if (nx > 1.0) nx = 1.0;
    if (ny < 0.0) ny = 0.0;
    if (ny > 1.0) ny = 1.0;
    return CGPointMake(r.origin.x + nx * r.size.width, r.origin.y + ny * r.size.height);
}

- (void)viewToTemp:(CGPoint)pt outTemp:(double *)tempC outPct:(double *)pct {
    CGRect r = [self plotRect];
    double nx = (pt.x - r.origin.x) / r.size.width;
    double ny = (pt.y - r.origin.y) / r.size.height;
    if (nx < 0.0) nx = 0.0;
    if (nx > 1.0) nx = 1.0;
    if (ny < 0.0) ny = 0.0;
    if (ny > 1.0) ny = 1.0;
    *tempC = KAZE_GRAPH_TEMP_MIN_C + nx * (KAZE_GRAPH_TEMP_MAX_C - KAZE_GRAPH_TEMP_MIN_C);
    *pct   = _minPct + ny * (100.0 - _minPct);
}

- (NSInteger)hitTestNode:(CGPoint)pt {
    NSInteger best = -1;
    CGFloat bestDist = kNodeHitRadius;
    for (int i = 0; i < _config.count; i++) {
        CGPoint p = [self pointToViewTemp:_config.pts[i].temp_c pct:_config.pts[i].pct];
        CGFloat d = hypot(pt.x - p.x, pt.y - p.y);
        if (d <= bestDist) {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

- (BOOL)isDarkAppearance {
    NSAppearanceName match = [self.effectiveAppearance
        bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    return [match isEqualToString:NSAppearanceNameDarkAqua];
}

- (void)drawRect:(NSRect)dirtyRect {
    (void)dirtyRect;
    CGContextRef ctx = [[NSGraphicsContext currentContext] CGContext];
    if (!ctx) return;

    BOOL dark = [self isDarkAppearance];
    BOOL isAuto = (_config.mode == KAZE_MODE_AUTO);
    CGRect b = self.bounds;
    CGRect r = [self plotRect];

    // Subtle rounded card background.
    CGPathRef cardPath = CGPathCreateWithRoundedRect(CGRectInset(b, 0.5, 0.5), 10.0, 10.0, NULL);
    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, cardPath);
    if (dark) {
        CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 0.045);
        CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.10);
    } else {
        CGContextSetRGBFillColor(ctx, 0.0, 0.0, 0.0, 0.035);
        CGContextSetRGBStrokeColor(ctx, 0.0, 0.0, 0.0, 0.09);
    }
    CGContextSetLineWidth(ctx, 1.0);
    CGContextDrawPath(ctx, kCGPathFillStroke);
    CGContextRestoreGState(ctx);
    CGPathRelease(cardPath);

    // Axis label typography.
    NSFont *axisFont = [NSFont monospacedDigitSystemFontOfSize:9.5 weight:NSFontWeightRegular];
    NSColor *axisColor = dark
        ? [NSColor colorWithWhite:1.0 alpha:0.42]
        : [NSColor colorWithWhite:0.0 alpha:0.45];
    NSDictionary *axisAttrs = @{
        NSFontAttributeName: axisFont,
        NSForegroundColorAttributeName: axisColor
    };

    // Horizontal grid lines (20%, 40%, 60%, 80%, 100%).
    CGContextSaveGState(ctx);
    CGContextSetLineWidth(ctx, 0.5);
    if (dark) {
        CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.08);
    } else {
        CGContextSetRGBStrokeColor(ctx, 0.0, 0.0, 0.0, 0.08);
    }
    for (int p = 20; p <= 100; p += 20) {
        if ((double)p < _minPct - 0.5) continue;
        CGPoint pt = [self pointToViewTemp:KAZE_GRAPH_TEMP_MIN_C pct:(double)p];
        CGFloat y = floor(pt.y) + 0.5;
        CGContextMoveToPoint(ctx, r.origin.x, y);
        CGContextAddLineToPoint(ctx, r.origin.x + r.size.width, y);
        CGContextStrokePath(ctx);

        NSString *lbl = [NSString stringWithFormat:@"%d", p];
        NSSize sz = [lbl sizeWithAttributes:axisAttrs];
        [lbl drawAtPoint:NSMakePoint(r.origin.x - sz.width - 6.0, y - sz.height * 0.5)
          withAttributes:axisAttrs];
    }

    // Vertical grid lines (40, 50, 60, 70, 80, 90 C).
    for (int tc = 40; tc <= 90; tc += 10) {
        CGPoint pt = [self pointToViewTemp:(double)tc pct:_minPct];
        CGFloat x = floor(pt.x) + 0.5;
        if (tc == (int)KAZE_TARGET_CEILING_C) {
            continue; // Drawn as accent ceiling line below.
        }
        CGContextMoveToPoint(ctx, x, r.origin.y);
        CGContextAddLineToPoint(ctx, x, r.origin.y + r.size.height);
        CGContextStrokePath(ctx);

        NSString *lbl = [NSString stringWithFormat:@"%d°", tc];
        NSSize sz = [lbl sizeWithAttributes:axisAttrs];
        [lbl drawAtPoint:NSMakePoint(x - sz.width * 0.5, r.origin.y - sz.height - 5.0)
          withAttributes:axisAttrs];
    }
    CGContextRestoreGState(ctx);

    // 80 C target ceiling dashed line.
    {
        CGPoint pt = [self pointToViewTemp:KAZE_TARGET_CEILING_C pct:_minPct];
        CGFloat x = floor(pt.x) + 0.5;
        CGContextSaveGState(ctx);
        CGFloat dash[2] = { 3.0, 3.0 };
        CGContextSetLineDash(ctx, 0.0, dash, 2);
        CGContextSetLineWidth(ctx, 1.0);
        CGContextSetRGBStrokeColor(ctx, 0.93, 0.58, 0.25, dark ? 0.55 : 0.65);
        CGContextMoveToPoint(ctx, x, r.origin.y);
        CGContextAddLineToPoint(ctx, x, r.origin.y + r.size.height);
        CGContextStrokePath(ctx);
        CGContextRestoreGState(ctx);

        NSDictionary *ceilAttrs = @{
            NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:9.5 weight:NSFontWeightMedium],
            NSForegroundColorAttributeName: [NSColor colorWithRed:0.93 green:0.58 blue:0.25 alpha:0.90]
        };
        NSString *lbl = @"80°";
        NSSize sz = [lbl sizeWithAttributes:ceilAttrs];
        [lbl drawAtPoint:NSMakePoint(x - sz.width * 0.5, r.origin.y - sz.height - 5.0)
          withAttributes:ceilAttrs];
    }

    // Smooth PCHIP spline path + soft gradient fill.
    const int kSamples = 180;
    CGMutablePathRef strokePath = CGPathCreateMutable();
    CGMutablePathRef fillPath   = CGPathCreateMutable();

    for (int i = 0; i <= kSamples; i++) {
        double frac = (double)i / (double)kSamples;
        double tc = KAZE_GRAPH_TEMP_MIN_C + frac * (KAZE_GRAPH_TEMP_MAX_C - KAZE_GRAPH_TEMP_MIN_C);
        double pc = kaze_curve_eval(&_config, tc, _minPct);
        CGPoint p = [self pointToViewTemp:tc pct:pc];
        if (i == 0) {
            CGPathMoveToPoint(strokePath, NULL, p.x, p.y);
            CGPathMoveToPoint(fillPath, NULL, p.x, r.origin.y);
            CGPathAddLineToPoint(fillPath, NULL, p.x, p.y);
        } else {
            CGPathAddLineToPoint(strokePath, NULL, p.x, p.y);
            CGPathAddLineToPoint(fillPath, NULL, p.x, p.y);
        }
        if (i == kSamples) {
            CGPathAddLineToPoint(fillPath, NULL, p.x, r.origin.y);
            CGPathCloseSubpath(fillPath);
        }
    }

    // Accent palette: serene jade-teal in Curve mode, calm slate in Auto mode.
    CGFloat ar = isAuto ? 0.55 : 0.24;
    CGFloat ag = isAuto ? 0.58 : 0.74;
    CGFloat ab = isAuto ? 0.62 : 0.66;

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, fillPath);
    CGContextClip(ctx);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGFloat comps[8] = {
        ar, ag, ab, isAuto ? 0.12 : 0.26,
        ar, ag, ab, 0.01
    };
    CGGradientRef grad = CGGradientCreateWithColorComponents(cs, comps, NULL, 2);
    CGContextDrawLinearGradient(
        ctx, grad,
        CGPointMake(r.origin.x, r.origin.y + r.size.height),
        CGPointMake(r.origin.x, r.origin.y),
        0
    );
    CGGradientRelease(grad);
    CGColorSpaceRelease(cs);
    CGContextRestoreGState(ctx);

    CGContextSaveGState(ctx);
    CGContextAddPath(ctx, strokePath);
    CGContextSetRGBStrokeColor(ctx, ar, ag, ab, isAuto ? 0.55 : 0.95);
    CGContextSetLineWidth(ctx, 2.0);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextStrokePath(ctx);
    CGContextRestoreGState(ctx);

    CGPathRelease(strokePath);
    CGPathRelease(fillPath);

    // Live temperature hairline + glowing marker on curve.
    if (_state.hot_c >= KAZE_SENSOR_MIN_C) {
        double liveTemp = (_state.smooth_c >= KAZE_SENSOR_MIN_C) ? _state.smooth_c : _state.hot_c;
        double curvePct = kaze_curve_eval(&_config, liveTemp, _minPct);
        CGPoint livePt = [self pointToViewTemp:liveTemp pct:curvePct];

        // Vertical drop hairline.
        CGContextSaveGState(ctx);
        CGContextSetRGBStrokeColor(ctx, ar, ag, ab, 0.35);
        CGContextSetLineWidth(ctx, 1.0);
        CGContextMoveToPoint(ctx, livePt.x, r.origin.y);
        CGContextAddLineToPoint(ctx, livePt.x, livePt.y);
        CGContextStrokePath(ctx);

        // Soft glow ring.
        CGFloat hr = 0.24, hg = 0.74, hb = 0.66;
        if (_state.hot_c >= 77.0)      { hr = 0.93; hg = 0.38; hb = 0.32; }
        else if (_state.hot_c >= 65.0) { hr = 0.94; hg = 0.65; hb = 0.25; }

        CGContextSetRGBFillColor(ctx, hr, hg, hb, 0.25);
        CGContextFillEllipseInRect(ctx, CGRectMake(livePt.x - 7.5, livePt.y - 7.5, 15.0, 15.0));
        CGContextSetRGBFillColor(ctx, hr, hg, hb, 1.0);
        CGContextFillEllipseInRect(ctx, CGRectMake(livePt.x - 3.5, livePt.y - 3.5, 7.0, 7.0));

        // Actual fan % hollow indicator at current temperature x.
        CGPoint actualPt = [self pointToViewTemp:liveTemp pct:(double)_state.fan_pct];
        CGContextSetRGBStrokeColor(ctx, dark ? 1.0 : 0.1, dark ? 1.0 : 0.1, dark ? 1.0 : 0.1, 0.75);
        CGContextSetLineWidth(ctx, 1.25);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(actualPt.x - 3.5, actualPt.y - 3.5, 7.0, 7.0));
        CGContextRestoreGState(ctx);
    }

    // Editable control points.
    for (int i = 0; i < _config.count; i++) {
        CGPoint p = [self pointToViewTemp:_config.pts[i].temp_c pct:_config.pts[i].pct];
        BOOL active = (i == _dragIndex || i == _hoverIndex);
        CGFloat rad = active ? 5.2 : 3.8;

        CGContextSaveGState(ctx);
        if (active) {
            CGContextSetRGBFillColor(ctx, ar, ag, ab, 0.25);
            CGContextFillEllipseInRect(ctx, CGRectMake(p.x - 9.0, p.y - 9.0, 18.0, 18.0));
        }
        if (dark) {
            CGContextSetRGBFillColor(ctx, 0.13, 0.14, 0.16, 1.0);
        } else {
            CGContextSetRGBFillColor(ctx, 0.98, 0.98, 0.99, 1.0);
        }
        CGContextFillEllipseInRect(ctx, CGRectMake(p.x - rad, p.y - rad, rad * 2.0, rad * 2.0));
        CGContextSetRGBStrokeColor(ctx, ar, ag, ab, isAuto ? 0.65 : 1.0);
        CGContextSetLineWidth(ctx, active ? 2.2 : 1.75);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(p.x - rad, p.y - rad, rad * 2.0, rad * 2.0));
        CGContextRestoreGState(ctx);
    }

    // Floating HUD badge while dragging or hovering a point.
    NSInteger tipIdx = (_dragIndex >= 0) ? _dragIndex : _hoverIndex;
    if (tipIdx >= 0 && tipIdx < _config.count) {
        double tc = _config.pts[tipIdx].temp_c;
        double pc = _config.pts[tipIdx].pct;
        double maxRpm = (_state.fan_max_rpm > 0.0) ? _state.fan_max_rpm : 4900.0;
        double minRpm = (_state.fan_min_rpm > 0.0) ? _state.fan_min_rpm : 1000.0;
        int rpm = (int)lround(kaze_pct_to_rpm(pc, minRpm, maxRpm));

        NSString *tip = [NSString stringWithFormat:@"%.0f° → %.0f%% · %d rpm", tc, pc, rpm];
        NSDictionary *tipAttrs = @{
            NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:10.0 weight:NSFontWeightMedium],
            NSForegroundColorAttributeName: dark ? [NSColor whiteColor] : [NSColor blackColor]
        };
        NSSize sz = [tip sizeWithAttributes:tipAttrs];
        CGPoint p = [self pointToViewTemp:tc pct:pc];

        CGFloat pw = sz.width + 12.0;
        CGFloat ph = sz.height + 6.0;
        CGFloat px = p.x - pw * 0.5;
        CGFloat py = p.y + 11.0;
        if (px < r.origin.x + 2.0) px = r.origin.x + 2.0;
        if (px + pw > r.origin.x + r.size.width - 2.0) px = r.origin.x + r.size.width - pw - 2.0;
        if (py + ph > r.origin.y + r.size.height - 2.0) py = p.y - ph - 11.0;

        CGRect pillRect = CGRectMake(px, py, pw, ph);
        CGPathRef pill = CGPathCreateWithRoundedRect(pillRect, 5.0, 5.0, NULL);
        CGContextSaveGState(ctx);
        CGContextAddPath(ctx, pill);
        if (dark) {
            CGContextSetRGBFillColor(ctx, 0.14, 0.15, 0.17, 0.92);
            CGContextSetRGBStrokeColor(ctx, 1.0, 1.0, 1.0, 0.16);
        } else {
            CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 0.94);
            CGContextSetRGBStrokeColor(ctx, 0.0, 0.0, 0.0, 0.14);
        }
        CGContextSetLineWidth(ctx, 0.75);
        CGContextDrawPath(ctx, kCGPathFillStroke);
        CGContextRestoreGState(ctx);
        CGPathRelease(pill);

        [tip drawAtPoint:NSMakePoint(px + 6.0, py + 3.0) withAttributes:tipAttrs];
    }
}

- (void)mouseMoved:(NSEvent *)event {
    CGPoint pt = [self convertPoint:event.locationInWindow fromView:nil];
    NSInteger idx = [self hitTestNode:pt];
    if (idx != _hoverIndex) {
        _hoverIndex = idx;
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseExited:(NSEvent *)event {
    (void)event;
    if (_hoverIndex != -1) {
        _hoverIndex = -1;
        [self setNeedsDisplay:YES];
    }
}

- (void)removeNodeAtIndex:(NSInteger)idx {
    if (_config.count <= KAZE_MIN_POINTS || idx < 0 || idx >= _config.count) {
        return;
    }
    for (int i = (int)idx; i < _config.count - 1; i++) {
        _config.pts[i] = _config.pts[i + 1];
    }
    _config.count--;
    _dragIndex = -1;
    _hoverIndex = -1;
    [self setNeedsDisplay:YES];
    [self.delegate graphViewDidChangeConfig:self];
}

- (void)rightMouseDown:(NSEvent *)event {
    CGPoint pt = [self convertPoint:event.locationInWindow fromView:nil];
    NSInteger idx = [self hitTestNode:pt];
    if (idx >= 0) {
        [self removeNodeAtIndex:idx];
    }
}

- (void)mouseDown:(NSEvent *)event {
    CGPoint pt = [self convertPoint:event.locationInWindow fromView:nil];
    NSInteger idx = [self hitTestNode:pt];

    if (event.modifierFlags & NSEventModifierFlagControl) {
        if (idx >= 0) {
            [self removeNodeAtIndex:idx];
        }
        return;
    }

    if (event.clickCount == 2) {
        if (idx >= 0) {
            [self removeNodeAtIndex:idx];
            return;
        }
        if (_config.count < KAZE_MAX_POINTS && CGRectContainsPoint([self plotRect], pt)) {
            double tc = 0.0, pc = 0.0;
            [self viewToTemp:pt outTemp:&tc outPct:&pc];
            tc = round(tc);
            pc = round(pc);
            _config.pts[_config.count].temp_c = tc;
            _config.pts[_config.count].pct = pc;
            _config.count++;
            kaze_config_normalise(&_config, _minPct);
            [self setNeedsDisplay:YES];
            [self.delegate graphViewDidChangeConfig:self];
        }
        return;
    }

    _dragIndex = idx;
    [self setNeedsDisplay:YES];
}

- (void)mouseDragged:(NSEvent *)event {
    if (_dragIndex < 0 || _dragIndex >= _config.count) return;
    CGPoint pt = [self convertPoint:event.locationInWindow fromView:nil];
    double tc = 0.0, pc = 0.0;
    [self viewToTemp:pt outTemp:&tc outPct:&pc];

    double loT = (_dragIndex > 0)
        ? (_config.pts[_dragIndex - 1].temp_c + 2.0)
        : KAZE_GRAPH_TEMP_MIN_C;
    double hiT = (_dragIndex < _config.count - 1)
        ? (_config.pts[_dragIndex + 1].temp_c - 2.0)
        : KAZE_GRAPH_TEMP_MAX_C;

    tc = round(tc);
    pc = round(pc);
    if (tc < loT) tc = loT;
    if (tc > hiT) tc = hiT;
    if (pc < _minPct) pc = _minPct;
    if (pc > 100.0) pc = 100.0;

    _config.pts[_dragIndex].temp_c = tc;
    _config.pts[_dragIndex].pct = pc;
    [self setNeedsDisplay:YES];
}

- (void)mouseUp:(NSEvent *)event {
    (void)event;
    if (_dragIndex >= 0) {
        _dragIndex = -1;
        kaze_config_normalise(&_config, _minPct);
        [self setNeedsDisplay:YES];
        [self.delegate graphViewDidChangeConfig:self];
    }
}

@end

// ---------------------------------------------------------------------------
// Application Controller (Menu bar item + Popover)
// ---------------------------------------------------------------------------
@interface KazeAppDelegate : NSObject <NSApplicationDelegate, NSPopoverDelegate, KazeGraphViewDelegate>
@end

@implementation KazeAppDelegate {
    NSStatusItem       *_statusItem;
    NSPopover          *_popover;
    KazeGraphView      *_graphView;
    NSSegmentedControl *_modeControl;
    NSTextField        *_cpuLabel;
    NSTextField        *_gpuLabel;
    NSTextField        *_fanLabel;
    NSTextField        *_statusDot;
    NSTextField        *_footerLabel;
    NSButton           *_showTempToggle;
    NSTimer            *_timer;

    kaze_smc_t    _smc;
    BOOL          _smcOpen;
    kaze_config_t _config;
    kaze_state_t  _state;
    double        _minPct;
    BOOL          _daemonActive;
    NSString     *_lastTitle;
    char          _configPath[512];
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;

    // Prevent duplicate menu bar items if launched twice.
    NSString *bid = [[NSBundle mainBundle] bundleIdentifier];
    if (bid) {
        NSArray<NSRunningApplication *> *running =
            [NSRunningApplication runningApplicationsWithBundleIdentifier:bid];
        if (running.count > 1) {
            [NSApp terminate:nil];
            return;
        }
    }

    resolve_config_path(_configPath, sizeof(_configPath));
    _smcOpen = kaze_smc_open(&_smc);
    _minPct = _smcOpen ? kaze_min_pct_for_fan(_smc.fan_min_rpm, _smc.fan_max_rpm) : 20.0;

    if (!kaze_config_load(_configPath, &_config, _minPct)) {
        kaze_config_preset(&_config, KAZE_PRESET_EARLY);
        kaze_config_normalise(&_config, _minPct);
    }

    _statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength:NSVariableStatusItemLength];
    NSStatusBarButton *btn = _statusItem.button;
    btn.title = @"";
    btn.imagePosition = NSImageOnly;
    btn.target = self;
    btn.action = @selector(togglePopover:);
    btn.toolTip = @"kaze — macOS fan curve";

    [self buildPopover];
    [self pollTelemetry];
    [self scheduleTimerWithInterval:2.0];
}

- (void)applicationWillTerminate:(NSNotification *)notification {
    (void)notification;
    [_timer invalidate];
    if (_smcOpen) {
        kaze_smc_close(&_smc);
        _smcOpen = NO;
    }
}

- (NSTextField *)makeLabel:(NSString *)text font:(NSFont *)font color:(NSColor *)color {
    NSTextField *tf = [NSTextField labelWithString:text];
    tf.font = font;
    tf.textColor = color;
    tf.lineBreakMode = NSLineBreakByTruncatingTail;
    return tf;
}

- (NSButton *)makeQuietButton:(NSString *)title action:(SEL)action {
    NSButton *b = [NSButton buttonWithTitle:title target:self action:action];
    b.bezelStyle = NSBezelStyleRecessed;
    b.font = [NSFont systemFontOfSize:11.0 weight:NSFontWeightRegular];
    b.showsBorderOnlyWhileMouseInside = YES;
    return b;
}

- (void)buildPopover {
    NSViewController *vc = [[NSViewController alloc] init];
    NSVisualEffectView *root = [[NSVisualEffectView alloc]
        initWithFrame:NSMakeRect(0, 0, kPopoverWidth, kPopoverHeight)];
    root.material = NSVisualEffectMaterialPopover;
    root.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    root.state = NSVisualEffectStateActive;

    CGFloat pad = 16.0;
    CGFloat w = kPopoverWidth - pad * 2.0;

    // Header: thermal dot + "kaze" title on left; Curve/Auto switch on right.
    _statusDot = [self makeLabel:@"●"
                            font:[NSFont systemFontOfSize:9.0]
                           color:[NSColor colorWithRed:0.24 green:0.74 blue:0.66 alpha:1.0]];
    _statusDot.frame = NSMakeRect(pad, kPopoverHeight - 31.0, 14.0, 16.0);
    [root addSubview:_statusDot];

    NSTextField *brand = [self makeLabel:@"kaze"
                                    font:[NSFont systemFontOfSize:14.0 weight:NSFontWeightMedium]
                                   color:[NSColor labelColor]];
    brand.frame = NSMakeRect(pad + 14.0, kPopoverHeight - 33.0, 80.0, 20.0);
    [root addSubview:brand];

    _modeControl = [NSSegmentedControl segmentedControlWithLabels:@[@"Curve", @"Auto"]
                                                     trackingMode:NSSegmentSwitchTrackingSelectOne
                                                           target:self
                                                           action:@selector(modeChanged:)];
    _modeControl.controlSize = NSControlSizeSmall;
    _modeControl.selectedSegment = (_config.mode == KAZE_MODE_AUTO) ? 1 : 0;
    _modeControl.frame = NSMakeRect(kPopoverWidth - pad - 116.0, kPopoverHeight - 33.0, 116.0, 22.0);
    [root addSubview:_modeControl];

    // Live telemetry strip.
    NSFont *statFont = [NSFont monospacedDigitSystemFontOfSize:12.0 weight:NSFontWeightMedium];
    _cpuLabel = [self makeLabel:@"CPU --°" font:statFont color:[NSColor labelColor]];
    _cpuLabel.frame = NSMakeRect(pad, kPopoverHeight - 60.0, 74.0, 18.0);
    [root addSubview:_cpuLabel];

    _gpuLabel = [self makeLabel:@"GPU --°" font:statFont color:[NSColor secondaryLabelColor]];
    _gpuLabel.frame = NSMakeRect(pad + 76.0, kPopoverHeight - 60.0, 74.0, 18.0);
    [root addSubview:_gpuLabel];

    _fanLabel = [self makeLabel:@"-- rpm · --%" font:statFont color:[NSColor secondaryLabelColor]];
    _fanLabel.alignment = NSTextAlignmentRight;
    _fanLabel.frame = NSMakeRect(pad + 150.0, kPopoverHeight - 60.0, w - 150.0, 18.0);
    [root addSubview:_fanLabel];

    // Interactive ramp graph.
    _graphView = [[KazeGraphView alloc] initWithFrame:NSMakeRect(pad, 78.0, w, 204.0)];
    _graphView.delegate = self;
    _graphView.config = _config;
    _graphView.minPct = _minPct;
    [root addSubview:_graphView];

    // Subtle edit hint.
    NSTextField *hint = [self makeLabel:@"Drag points · Double-click to add · Right-click to remove"
                                   font:[NSFont systemFontOfSize:9.5 weight:NSFontWeightRegular]
                                  color:[NSColor tertiaryLabelColor]];
    hint.alignment = NSTextAlignmentCenter;
    hint.frame = NSMakeRect(pad, 58.0, w, 14.0);
    [root addSubview:hint];

    // Presets + Quit row.
    NSButton *btnEarly = [self makeQuietButton:@"Early" action:@selector(presetEarly:)];
    btnEarly.frame = NSMakeRect(pad, 28.0, 48.0, 22.0);
    [root addSubview:btnEarly];

    NSButton *btnQuiet = [self makeQuietButton:@"Quiet" action:@selector(presetQuiet:)];
    btnQuiet.frame = NSMakeRect(pad + 52.0, 28.0, 48.0, 22.0);
    [root addSubview:btnQuiet];

    NSButton *btnCool = [self makeQuietButton:@"Cool" action:@selector(presetCool:)];
    btnCool.frame = NSMakeRect(pad + 104.0, 28.0, 46.0, 22.0);
    [root addSubview:btnCool];

    _showTempToggle = [NSButton buttonWithTitle:@"Show °C" target:self action:@selector(toggleShowTemp:)];
    _showTempToggle.buttonType = NSButtonTypePushOnPushOff;
    _showTempToggle.bezelStyle = NSBezelStyleRecessed;
    _showTempToggle.font = [NSFont systemFontOfSize:11.0 weight:NSFontWeightRegular];
    _showTempToggle.state = _config.show_temp_in_bar ? NSControlStateValueOn : NSControlStateValueOff;
    _showTempToggle.toolTip = @"Show hottest CPU/GPU core °C beside fan % in menu bar";
    _showTempToggle.frame = NSMakeRect(kPopoverWidth - pad - 114.0, 28.0, 64.0, 22.0);
    [root addSubview:_showTempToggle];

    NSButton *btnQuit = [self makeQuietButton:@"Quit" action:@selector(quitApp:)];
    btnQuit.frame = NSMakeRect(kPopoverWidth - pad - 44.0, 28.0, 44.0, 22.0);
    [root addSubview:btnQuit];

    // Footer status line.
    _footerLabel = [self makeLabel:@""
                              font:[NSFont monospacedDigitSystemFontOfSize:9.5 weight:NSFontWeightRegular]
                             color:[NSColor tertiaryLabelColor]];
    _footerLabel.frame = NSMakeRect(pad, 9.0, w, 14.0);
    [root addSubview:_footerLabel];

    vc.view = root;
    _popover = [[NSPopover alloc] init];
    _popover.contentViewController = vc;
    _popover.contentSize = NSMakeSize(kPopoverWidth, kPopoverHeight);
    _popover.behavior = NSPopoverBehaviorTransient;
    _popover.delegate = self;
}

- (void)scheduleTimerWithInterval:(NSTimeInterval)interval {
    [_timer invalidate];
    _timer = [NSTimer scheduledTimerWithTimeInterval:interval
                                              target:self
                                            selector:@selector(pollTelemetry)
                                            userInfo:nil
                                             repeats:YES];
    _timer.tolerance = interval * 0.25;
}

- (void)togglePopover:(id)sender {
    (void)sender;
    if (_popover.isShown) {
        [_popover performClose:nil];
    } else {
        // Reload config from disk in case it was edited externally.
        kaze_config_t fresh;
        if (kaze_config_load(_configPath, &fresh, _minPct)) {
            _config = fresh;
            _graphView.config = _config;
            _modeControl.selectedSegment = (_config.mode == KAZE_MODE_AUTO) ? 1 : 0;
            _showTempToggle.state = _config.show_temp_in_bar ? NSControlStateValueOn : NSControlStateValueOff;
        }
        [self pollTelemetry];
        [self scheduleTimerWithInterval:1.0];
        [_popover showRelativeToRect:_statusItem.button.bounds
                              ofView:_statusItem.button
                       preferredEdge:NSRectEdgeMinY];
        [NSApp activateIgnoringOtherApps:YES];
    }
}

- (void)popoverDidClose:(NSNotification *)notification {
    (void)notification;
    [self scheduleTimerWithInterval:2.0];
}

- (void)saveConfig {
    kaze_config_normalise(&_config, _minPct);
    _graphView.config = _config;
    (void)kaze_config_save(_configPath, &_config, _minPct);
}

- (void)graphViewDidChangeConfig:(KazeGraphView *)view {
    _config = view.config;
    [self saveConfig];
}

- (void)modeChanged:(NSSegmentedControl *)sender {
    _config.mode = (sender.selectedSegment == 1) ? KAZE_MODE_AUTO : KAZE_MODE_CURVE;
    [self saveConfig];
    [_graphView setNeedsDisplay:YES];
}

- (void)applyPreset:(kaze_preset_t)preset {
    kaze_mode_t keepMode = _config.mode;
    bool keepShowTemp = _config.show_temp_in_bar;
    kaze_config_preset(&_config, preset);
    _config.mode = keepMode;
    _config.show_temp_in_bar = keepShowTemp;
    [self saveConfig];
    [_graphView setNeedsDisplay:YES];
}

- (void)toggleShowTemp:(NSButton *)sender {
    _config.show_temp_in_bar = (sender.state == NSControlStateValueOn);
    [self saveConfig];
    [self updateMenuBarTitle];
}

- (NSImage *)renderMenuBarImageTemp:(NSString *)tempText fan:(NSString *)fanText {
    NSFont *topFont = [NSFont systemFontOfSize:7.0 weight:NSFontWeightMedium];
    NSFont *valFont = [NSFont monospacedDigitSystemFontOfSize:11.5 weight:NSFontWeightMedium];

    NSDictionary *topAttrs = @{
        NSFontAttributeName: topFont,
        NSForegroundColorAttributeName: [NSColor blackColor]
    };
    NSDictionary *valAttrs = @{
        NSFontAttributeName: valFont,
        NSForegroundColorAttributeName: [NSColor blackColor]
    };

    NSString *fanHdr = @"FAN";
    CGFloat fanColW = ceil(fmax([fanHdr sizeWithAttributes:topAttrs].width,
                                [fanText sizeWithAttributes:valAttrs].width));

    CGFloat colGap = 11.0;
    CGFloat padX   = 2.0;
    CGFloat tempColW = 0.0;
    NSString *tempHdr = @"MAX";
    if (tempText != nil) {
        tempColW = ceil(fmax([tempHdr sizeWithAttributes:topAttrs].width,
                             [tempText sizeWithAttributes:valAttrs].width));
    }

    CGFloat totalW = padX * 2.0 + fanColW + (tempText != nil ? (tempColW + colGap) : 0.0);
    CGFloat totalH = 22.0;

    NSImage *img = [NSImage imageWithSize:NSMakeSize(totalW, totalH)
                                  flipped:NO
                           drawingHandler:^BOOL(NSRect dstRect) {
        (void)dstRect;
        CGFloat x = padX;
        CGFloat topY = 12.0;
        CGFloat valY = 0.5;

        if (tempText != nil) {
            [tempHdr drawAtPoint:NSMakePoint(x, topY) withAttributes:topAttrs];
            [tempText drawAtPoint:NSMakePoint(x, valY) withAttributes:valAttrs];
            x += tempColW + colGap;
        }
        [fanHdr drawAtPoint:NSMakePoint(x, topY) withAttributes:topAttrs];
        [fanText drawAtPoint:NSMakePoint(x, valY) withAttributes:valAttrs];
        return YES;
    }];
    img.template = YES;
    return img;
}

- (void)updateMenuBarTitle {
    NSString *fanText = (_state.fan_max_rpm > 0.0)
        ? [NSString stringWithFormat:@"%d%%", _state.fan_pct]
        : @"--%";
    NSString *tempText = nil;
    if (_config.show_temp_in_bar) {
        tempText = (_state.hot_c >= KAZE_SENSOR_MIN_C)
            ? [NSString stringWithFormat:@"%.0f°C", _state.hot_c]
            : @"--°C";
    }
    NSString *key = tempText
        ? [NSString stringWithFormat:@"%@|%@", tempText, fanText]
        : fanText;
    if (![key isEqualToString:_lastTitle]) {
        _lastTitle = key;
        _statusItem.button.image = [self renderMenuBarImageTemp:tempText fan:fanText];
    }
}

- (void)presetEarly:(id)sender { (void)sender; [self applyPreset:KAZE_PRESET_EARLY]; }
- (void)presetQuiet:(id)sender { (void)sender; [self applyPreset:KAZE_PRESET_QUIET]; }
- (void)presetCool:(id)sender  { (void)sender; [self applyPreset:KAZE_PRESET_COOL];  }
- (void)quitApp:(id)sender     { (void)sender; [NSApp terminate:nil]; }

- (void)pollTelemetry {
    kaze_state_t st;
    memset(&st, 0, sizeof(st));
    BOOL freshDaemon = NO;

    if (kaze_state_read(KAZE_STATE_PATH, &st)) {
        int64_t age = (int64_t)time(NULL) - st.timestamp_s;
        if (age >= -2 && age <= KAZE_STATE_STALE_S) {
            freshDaemon = YES;
        }
    }

    if (!freshDaemon && _smcOpen) {
        // Direct read-only fallback when kazed is not yet installed/running.
        kaze_temps_t temps;
        kaze_fan_t fan;
        if (kaze_smc_read_temps(&_smc, &temps)) {
            st.cpu_max_c = temps.cpu_max_c;
            st.gpu_max_c = temps.gpu_max_c;
            st.hot_c = temps.hot_c;
            st.smooth_c = temps.hot_c;
            snprintf(st.hot_sensor, sizeof(st.hot_sensor), "%s", temps.hot_sensor);
        }
        if (kaze_smc_read_fan(&_smc, &fan)) {
            st.fan_rpm = fan.actual_rpm;
            st.fan_min_rpm = fan.min_rpm;
            st.fan_max_rpm = fan.max_rpm;
            st.target_rpm = fan.target_rpm;
            st.fan_pct = kaze_rpm_to_pct(fan.actual_rpm, fan.max_rpm);
            st.target_pct = kaze_rpm_to_pct(fan.target_rpm, fan.max_rpm);
            st.smc_mode = fan.mode;
        }
        st.mode = _config.mode;
    }

    _state = st;
    _daemonActive = freshDaemon;
    if (st.fan_min_rpm > 0.0 && st.fan_max_rpm > 0.0) {
        _minPct = kaze_min_pct_for_fan(st.fan_min_rpm, st.fan_max_rpm);
    }

    // Update zen menu bar readout only when string actually changes.
    [self updateMenuBarTitle];

    // Only touch popover views while visible (0 UI work when closed).
    if (!_popover.isShown) {
        return;
    }

    _cpuLabel.stringValue = (st.cpu_max_c >= KAZE_SENSOR_MIN_C)
        ? [NSString stringWithFormat:@"CPU %.0f°", st.cpu_max_c]
        : @"CPU --°";
    _gpuLabel.stringValue = (st.gpu_max_c >= KAZE_SENSOR_MIN_C)
        ? [NSString stringWithFormat:@"GPU %.0f°", st.gpu_max_c]
        : @"GPU --°";
    _fanLabel.stringValue = [NSString stringWithFormat:@"%.0f rpm · %d%%", st.fan_rpm, st.fan_pct];

    NSColor *dotColor = [NSColor colorWithRed:0.24 green:0.74 blue:0.66 alpha:1.0];
    if (st.hot_c >= 77.0) {
        dotColor = [NSColor colorWithRed:0.93 green:0.38 blue:0.32 alpha:1.0];
    } else if (st.hot_c >= 65.0) {
        dotColor = [NSColor colorWithRed:0.94 green:0.65 blue:0.25 alpha:1.0];
    }
    _statusDot.textColor = dotColor;

    if (freshDaemon) {
        if (st.failsafe_active) {
            _footerLabel.stringValue = [NSString stringWithFormat:@"safety override active · %s", st.hot_sensor];
        } else if (st.clash_reasserts > 0) {
            _footerLabel.stringValue = [NSString stringWithFormat:@"daemon active · %s · %u re-asserts",
                st.hot_sensor, st.clash_reasserts];
        } else {
            _footerLabel.stringValue = [NSString stringWithFormat:@"daemon active · %s · target %d%%",
                st.hot_sensor, st.target_pct];
        }
    } else {
        _footerLabel.stringValue = @"monitor only · run sudo ./scripts/install.sh";
    }

    _graphView.state = _state;
    _graphView.minPct = _minPct;
    _graphView.daemonActive = _daemonActive;
    [_graphView setNeedsDisplay:YES];
}

@end

int main(int argc, const char **argv) {
    (void)argc;
    (void)argv;
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        app.activationPolicy = NSApplicationActivationPolicyAccessory;
        KazeAppDelegate *delegate = [[KazeAppDelegate alloc] init];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
