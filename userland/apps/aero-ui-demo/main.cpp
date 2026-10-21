#include <aero/aero.hpp>

namespace {

struct DemoState {
    Aero::Label *message;
    Aero::TextField *field;
    Aero::ListView *list;
    Aero::ScrollView *scroll;
};

void updateMessage(void *context)
{
    DemoState *state=static_cast<DemoState *>(context);
    if(state && state->message) {
        (void)state->message->setText(state->list && state->list->selectedIndex()>=0 ?
            "A list entry is selected. Use the keyboard or mouse to change it." :
            "Native widgets, scrolling, and Inter are working.");
    }
}

void scrollToTop(void *context)
{
    DemoState *state=static_cast<DemoState *>(context);
    if(state && state->scroll) { state->scroll->scrollTo(0); }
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
    Aero::ScrollView *scroll=app.make<Aero::ScrollView>();
    Aero::Layout *content=app.make<Aero::Layout>(Aero::Direction::Vertical,8,6);
    Aero::Layout *nested=app.make<Aero::Layout>(Aero::Direction::Horizontal,4,8);
    Aero::Button *update=app.make<Aero::Button>("Update message");
    Aero::Button *clear=app.make<Aero::Button>("Clear text field");
    Aero::Button *top=app.make<Aero::Button>("Scroll to top");
    Aero::Label *scrollLabel=app.make<Aero::Label>("Wheel or drag the scrollbar to browse.");
    Aero::ListView *list=app.make<Aero::ListView>();
    DrawingPanel *drawing=app.make<DrawingPanel>();
    if(!heading || !message || !field || !actions || !scroll || !content || !nested || !update ||
       !clear || !top || !scrollLabel || !list || !drawing) {
        return static_cast<int>(app.error());
    }

    DemoState state={message,field,list,scroll};
    update->setOnClick(updateMessage,&state);
    clear->setOnClick(clearField,&state);
    top->setOnClick(scrollToTop,&state);
    (void)drawing->setStretch(1);
    (void)content->setBounds(0,0,560,340);
    (void)scroll->setStretch(1);
    (void)nested->setStretch(1);
    (void)list->setBounds(0,0,540,180);
    static const char *const entries[]={
        "Desktop","Documents","Downloads","Pictures","Projects","Music","Videos","Applications",
        "Archive","Backups","Books","Code","Design","Games","Invoices","Logs",
        "Media","Notes","Packages","Public","Reports","Screenshots","Shared","Templates",
        "Tools","Work","Workspace","System","Drivers","Fonts","Libraries","Settings",
        "Temporary","Themes","Users","Utilities","Virtual Machines","Web"
    };
    for(unsigned int index=0;index<sizeof(entries)/sizeof(entries[0]);++index) {
        if(!list->addItem(entries[index])) { return static_cast<int>(app.error()); }
    }

    if(!root->add(heading,38) || !root->add(message,20) || !root->add(field,32) ||
       !root->add(actions,34) || !actions->add(update,32) || !actions->add(clear,32) || !root->add(scroll,120) ||
       !scroll->setContent(content) || !content->add(scrollLabel,20) || !content->add(nested,32) ||
       !nested->add(top,32) || !nested->add(app.make<Aero::Label>("Native Aero controls"),24) ||
       !content->add(list,156) || !content->add(drawing,68)) { return 1; }
    (void)list->setBounds(0,0,540,180);
    if(!window->show()) { return 1; }
    return app.run();
}
