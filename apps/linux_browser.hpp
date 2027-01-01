#pragma once
#include "core.hpp"
#include <QtWidgets>
#include <QtConcurrent>
class ProgramBrowser final : public QWidget {
  std::string peer;
  std::vector<std::pair<std::string, QString>> path;
  QTreeWidget *items = new QTreeWidget;
  QString device;
  QLabel *location = new QLabel, *status = new QLabel;
  QPushButton *up = new QPushButton("上一级");
  void load(std::string program = {}) {
    QStringList parts{device};
    for (auto &v : path)
      parts << v.second;
    location->setText(parts.join(" / "));
    status->setText(program.empty() ? "正在加载…" : "正在启动…");
    up->setEnabled(false);
    items->setEnabled(false);
    if (program.empty())
      items->clear();
    using Reply = std::pair<riox::Items, bool>;
    auto watcher = new QFutureWatcher<Reply>(this);
    connect(
        watcher, &QFutureWatcher<Reply>::finished, this,
        [this, watcher, program] {
          auto ans = watcher->result();
          watcher->deleteLater();
          if (program.empty())
            for (char kind : {'d', 'a'})
              for (auto &[id, name] : ans.first)
                if (!id.empty() && id[0] == kind) {
                  auto icon = style()->standardIcon(
                      kind == 'd' ? QStyle::SP_DirIcon : QStyle::SP_FileIcon);
                  auto item = new QTreeWidgetItem(
                      items, {QString::fromStdString(name),
                              kind == 'd' ? "文件夹" : "可执行文件"});
                  item->setIcon(0, icon);
                  auto action = new QPushButton(kind == 'd' ? "打开" : "启动");
                  items->setItemWidget(item, 2, action);
                  connect(action, &QPushButton::clicked, this, [this, item] {
                    items->setCurrentItem(item);
                    activate();
                  });
                  item->setData(0, Qt::UserRole, QString::fromStdString(id));
                }
          up->setEnabled(!path.empty());
          items->setEnabled(true);
          status->setText(
              !ans.second        ? "无法访问，请检查目标机版本、目录和启动权限"
              : !program.empty() ? "已请求启动"
              : items->topLevelItemCount() ? "双击进入目录或启动应用"
                                           : "没有可启动的程序");
        });
    auto token = path.empty() ? std::string{} : path.back().first;
    watcher->setFuture(
        QtConcurrent::run([key = peer, token, program]() -> Reply {
          try {
            if (program.empty())
              return {riox::browse(key, token), true};
            riox::openEntry(key, program);
            return {{}, true};
          } catch (...) {
            return {{}, false};
          }
        }));
  }
  void activate() {
    auto item = items->currentItem();
    if (!items->isEnabled() || !item)
      return;
    auto id = item->data(0, Qt::UserRole).toString().toStdString();
    if (id[0] == 'd') {
      path.emplace_back(id, item->text(0));
      load();
    } else
      load(id);
  }

public:
  std::function<void()> done;
  ProgramBrowser(QWidget *parent, std::string id, QString title)
      : QWidget(parent), peer(std::move(id)), device(title) {
    setWindowTitle("浏览应用目录 — " + title);

    auto layout = new QVBoxLayout(this);
    auto bar = new QHBoxLayout;
    auto back = new QPushButton("返回应用");
    bar->addWidget(new QLabel("浏览目录"), 1);
    bar->addWidget(back);
    layout->addLayout(bar);
    connect(back, &QPushButton::clicked, this, [this] {
      if (done)
        done();
    });
    items->setHeaderLabels({"名称", "类型", "操作"});
    items->setRootIsDecorated(false);
    items->header()->setStretchLastSection(false);
    items->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    items->setColumnWidth(1, 170);
    items->setColumnWidth(2, 100);
    auto header = new QHBoxLayout;
    location->setTextFormat(Qt::PlainText);
    location->setWordWrap(true);
    header->addWidget(up);
    header->addWidget(location, 1);
    layout->addLayout(header);
    layout->addWidget(items);
    auto bottom = new QHBoxLayout;
    bottom->addWidget(status, 1);
    layout->addLayout(bottom);
    connect(items, &QTreeWidget::itemActivated, this,
            &ProgramBrowser::activate);
    connect(up, &QPushButton::clicked, this, [this] {
      if (!path.empty())
        path.pop_back();
      load();
    });
    load();
  }
};
