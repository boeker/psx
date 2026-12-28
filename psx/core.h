#ifndef PSX_CORE_H
#define PSX_CORE_H

#include "rendering/presenter.h"
#include "rendering/rasterizer.h"
#include "bus.h"

namespace PSX {

class Core {
public:
    Bus bus;

public:
    Core();
    void reset();

    void install_presenter(PSX::Rendering::Presenter *presenter);
    void install_rasterizer(PSX::Rendering::Rasterizer *rasterizer);

    void emulateStep();
    void emulateBlock();
    void emulateUntilVBLANK();
    void run();
};

}

#endif
