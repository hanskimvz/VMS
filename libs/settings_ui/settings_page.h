#ifndef SETTINGS_PAGE_H
#define SETTINGS_PAGE_H

#include <QWidget>

class AppSettings;
class QGroupBox;
class QLabel;

// SystemSettingsWidget 에 들어가는 설정 페이지 하나.
// load() 로 화면을 채우고, 사용자가 무엇이든 바꾸면 changed() 를 내고, Apply 때 validate() → save() 가 불린다.
class SettingsPage : public QWidget {
    Q_OBJECT

public:
    explicit SettingsPage(QWidget* parent = nullptr);

    virtual void load(const AppSettings& settings) = 0;
    // 저장할 수 없는 값이 있으면 false 를 돌려주고 error 에 사용자에게 보여 줄 이유를 넣는다.
    virtual bool validate(QString* error);
    virtual void save(AppSettings& settings) = 0;

signals:
    void changed();

protected:
    // 모든 페이지가 같은 모양의 그룹 상자와 설명 글을 쓰도록 여기서 만든다.
    static QGroupBox* createGroup(const QString& title, QWidget* parent);
    static QLabel* createHint(const QString& text, QWidget* parent);
};

#endif // SETTINGS_PAGE_H
