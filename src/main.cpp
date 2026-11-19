#include "serial/frame_link.h"
#include "ui/user_interface.h"

int main()
{
    FrameLink link;
    UserInterface ui(link);
    ui.run();
}
