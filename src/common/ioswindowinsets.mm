#include "ioswindowinsets.h"

#include <cmath>
#include <QWindow>
#import <UIKit/UIKit.h>

namespace ioswindowinsets
{

HeaderInsets headerInsets(QWindow* window, double headerHeight)
{
    HeaderInsets result;
    if (!window)
        return result;

    UIView* view = reinterpret_cast<UIView*>(window->winId());
    if (!view)
        return result;

    // Reserve traffic-light space only in windowed mode; keep full-screen headers flush.
    UIWindow* uiWindow = view.window;
    if (uiWindow && uiWindow.screen) {
        const CGSize windowSize = uiWindow.bounds.size;
        const CGSize screenSize = uiWindow.screen.bounds.size;
        if (std::abs(windowSize.width - screenSize.width) < 1.0 &&
            std::abs(windowSize.height - screenSize.height) < 1.0) {
            return result;
        }
    }

    if (@available(iOS 26.0, *)) {
        UIViewLayoutRegion* region = nil;
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
        if (@available(iOS 27.1, *)) {
            const CGFloat extent = headerHeight > 0.0 ? static_cast<CGFloat>(headerHeight) : 52.0;
            region = [UIViewLayoutRegion layoutRegionForBarOnEdge:UIRectEdgeTop extent:extent];
        } else {
            region = [UIViewLayoutRegion
                safeAreaLayoutRegionWithCornerAdaptation:UIViewLayoutRegionAdaptivityAxisHorizontal];
        }
#else
        Q_UNUSED(headerHeight);
        region =
            [UIViewLayoutRegion safeAreaLayoutRegionWithCornerAdaptation:UIViewLayoutRegionAdaptivityAxisHorizontal];
#endif
        UILayoutGuide* guide = [view layoutGuideForLayoutRegion:region];
        if (guide) {
            const CGRect bounds = view.bounds;
            const CGRect frame = guide.layoutFrame;
            if (!CGRectIsEmpty(frame) && !CGRectIsEmpty(bounds)) {
                const CGFloat left = CGRectGetMinX(frame) - CGRectGetMinX(bounds);
                const CGFloat right = CGRectGetMaxX(bounds) - CGRectGetMaxX(frame);
                if (left > 0.0)
                    result.left = static_cast<double>(left);
                if (right > 0.0)
                    result.right = static_cast<double>(right);
            }
        }
    }
    return result;
}

} // namespace ioswindowinsets
