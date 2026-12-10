#ifndef COMMON_IOSWINDOWINSETS_H
#define COMMON_IOSWINDOWINSETS_H

class QWindow;

namespace ioswindowinsets
{

struct HeaderInsets {
    double left = 0.0;
    double right = 0.0;
};

HeaderInsets headerInsets(QWindow* window, double headerHeight);

} // namespace ioswindowinsets

#endif // COMMON_IOSWINDOWINSETS_H
