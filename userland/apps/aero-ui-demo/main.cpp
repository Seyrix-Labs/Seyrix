#include <aero/aero.hpp>

namespace {

struct DemoState {
    Aero::Label *message;
    Aero::TextField *field;
};

void updateMessage(void *context)
{
    DemoState *state=static_cast<DemoState *>(context);
    if(state && state->message) { (void)state->message->setText("Native widgets, compositor events, and Inter are working."); }
}

void clearField(void *context)
{
    DemoState *state=static_cast<DemoState *>(context);
    if(state && state->field) { state->field->clear(); state->field->requestFocus(); }
}

class DrawingPanel final : public Aero::Widget {
public:
    DrawingPanel() { (void)setBounds(0,0,220,68); }
    Aero::Size preferredSize() const override { return {220,68}; }
    Aero::Size minimumSize() const override { return {100,48}; }
protected:
    void paint(Aero::Canvas &canvas,int32_t x,int32_t y) override
    {
        Aero::Rect area=bounds();
        const Aero::Theme &colors=theme();
        (void)canvas.fillRoundedRect({x,y,area.width,area.height},10,colors.secondary);
        (void)canvas.fillRoundedRect({x+12,y+12,44,44},10,colors.accent);
        (void)canvas.fillRect({x+72,y+16,92,8},colors.muted);
        (void)canvas.fillRect({x+72,y+32,124,8},colors.text);
        (void)canvas.drawLine({x+12,y+58},{x+(int32_t)area.width-12,y+58},colors.border);
    }
};

}

extern "C" int main()
{
    Aero::Application app(AERO_APP_UI_DEMO);
    Aero::Window *window=app.createWindow("Aero UI Demo",640,360);
    if(!window) { return static_cast<int>(app.error()); }

    Aero::Layout *root=app.make<Aero::Layout>(Aero::Direction::Vertical,12,8);
    if(!root) { return static_cast<int>(app.error()); }
    (void)root->setStretch(1);
    (void)root->setBounds(0,0,640,360);
    if(!window->addChild(root)) { return 1; }

    Aero::Label *heading=app.make<Aero::Label>("Aero UI",Aero::Font::System(28,Aero::FontWeight::Semibold));
    Aero::Label *message=app.make<Aero::Label>("A native C++ application framework for Seyrix.");
    Aero::TextField *field=app.make<Aero::TextField>(48);
    Aero::Layout *actions=app.make<Aero::Layout>(Aero::Direction::Horizontal,0,10);
    Aero::Button *update=app.make<Aero::Button>("Update message");
    Aero::Button *clear=app.make<Aero::Button>("Clear text field");
    DrawingPanel *drawing=app.make<DrawingPanel>();
    if(!heading || !message || !field || !actions || !update || !clear || !drawing) {
        return static_cast<int>(app.error());
    }

    DemoState state={message,field};
    update->setOnClick(updateMessage,&state);
    clear->setOnClick(clearField,&state);
    (void)drawing->setStretch(1);

    if(!root->add(heading,38) || !root->add(message,20) || !root->add(field,32) ||
       !root->add(actions,34) || !actions->add(update,32) || !actions->add(clear,32) ||
       !root->add(drawing,68)) { return 1; }
    if(!window->show()) { return 1; }
    return app.run();
}
