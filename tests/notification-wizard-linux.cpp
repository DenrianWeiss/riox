#include <QtWidgets>
#include "../apps/notifications/sync.hpp"

namespace notices {
bool gnome = true;
static int changes = 0;
void Engine::configure(Config c) { c.setup=true; prefs=c; changes++; }
void poll() {}
#include "../apps/notifications/linux_wizard.hpp"
}

int main(int argc,char **argv) {
  QApplication application(argc,argv);
  using namespace notices;
  QTimer::singleShot(0,[]{
    auto d=qobject_cast<QWizard*>(QApplication::activeModalWidget());
    if(!d || d->pageIds().size()!=2 || d->currentId()!=0) std::abort();
    d->next();
    auto options=d->currentPage()->findChildren<QCheckBox*>();
    if(options.size()!=2 || !options[0]->isChecked() || options[1]->isChecked())std::abort();
    options[1]->click();
    d->back();
    d->next();
    if(!options[1]->isChecked() || !d->currentPage()->findChildren<QListWidget*>().isEmpty())std::abort();
    d->accept();
  });
  wizard(nullptr);
  if(changes!=1||!engine().prefs.send||!engine().prefs.receive)return 1;
  QTimer::singleShot(0,[]{qobject_cast<QWizard*>(QApplication::activeModalWidget())->reject();});
  wizard(nullptr);
  if(changes!=1||!engine().prefs.send)return 2;
  engine().prefs={};
  QTimer::singleShot(0,[]{qobject_cast<QWizard*>(QApplication::activeModalWidget())->reject();});
  wizard(nullptr);
  if(changes!=2||engine().prefs.send||engine().prefs.receive||!engine().prefs.setup)return 3;
  puts("Qt wizard navigation, defaults, cancel and skip passed");
}
