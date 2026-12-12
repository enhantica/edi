#include <QCoreApplication>
#include <cstdio>
#include "graphics_adapter.hpp"
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    std::printf("HEADER graphics: Direct3D 11, %s\n", qPrintable(edi_app::direct3d_adapter_details()));
    return 0;
}
