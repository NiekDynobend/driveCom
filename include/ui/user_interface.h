#ifndef USER_INTERFACE_H
#define USER_INTERFACE_H

class FrameLink;

class UserInterface {
public:
    explicit UserInterface(FrameLink& link);
    void run();

private:
    FrameLink& link_;
};

#endif
