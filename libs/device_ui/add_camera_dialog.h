#ifndef ADD_CAMERA_DIALOG_H
#define ADD_CAMERA_DIALOG_H

#include <QDialog>
#include <QLineEdit>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QLabel>
#include <QGroupBox>
#include <QFormLayout>
#include <QTextEdit>
#include "camera.h"

#include "onvif_gateway.h"
class CameraDirectory;
class EngineClient;
class StreamReceiver;
class VideoWidget;

class AddCameraDialog : public QDialog {
    Q_OBJECT
    
public:
    explicit AddCameraDialog(OnvifGateway* onvifClient, QWidget* parent = nullptr);
    ~AddCameraDialog();

    // 새 장치를 추가할 때 미리 채워 두는 계정 이름. 시스템 설정(Network / ONVIF)에서 바꾼다. 기본값 "root".
    static QString defaultUsername();
    // 수정 모드에서 비밀번호를 다시 넣지 않았을 때의 미리보기는 카메라에 직접 붙을 수 없으므로(화면은 저장된
    // 비밀번호를 모른다) 엔진의 라이브 중계로 받는다. 그때 쓸 엔진 연결. 프로그램이 시작할 때 한 번 준다.
    static void setPreviewEngine(EngineClient* client);
    // 그룹 칸의 목록(이미 쓰이고 있는 그룹 이름)을 여기서 읽는다. 프로그램이 시작할 때 한 번 정한다.
    static void setGroupDirectory(CameraDirectory* directory);
    
    CameraInfo getCameraInfo() const;
    QString getCameraId() const { return m_editingCameraId; }
    bool isEditMode() const { return !m_editingCameraId.isEmpty(); }
    
    void setDeviceInfo(const QString& ip, const QString& name, const QString& serviceUrl = QString(), const QString& model = QString());
    void setCameraInfo(const CameraInfo& info);
    void setCredentials(const QString& username, const QString& password);
    // 현재 폼 값으로 접속 테스트를 시작한다. 검색 결과에서 자격 증명을 미리 채워 열 때 쓴다.
    void startConnectionTest();
    
private slots:
    void onTypeChanged(int index);
    void onTestConnection();
    void onGetProfiles();
    void onMainProfileChanged(int index);
    void onSubProfileChanged(int index);
    void onCapabilitiesReceived(const OnvifCapabilities& capabilities);
    void onDeviceInformationReceived(const OnvifDeviceInfo& info);
    void onProfilesReceived(const QList<OnvifProfile>& profiles);
    void onStreamUriReceived(const QString& profileToken, const QString& uri);
    void onOnvifError(const QString& message);
    void validate();
    
private:
    void setupUi();
    void setupConnections();
    void updateFieldsVisibility();
    void stopPreview();
    void startPreview(const QString& rtspUrl);
    void appendLog(const QString& message);
    
    OnvifGateway* m_onvifClient;
    StreamReceiver* m_previewReceiver = nullptr;
    
    // Basic info
    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_modelEdit = nullptr;
    QLineEdit* m_serialNumberEdit = nullptr;
    QLineEdit* m_manufacturerEdit = nullptr;
    QComboBox* m_typeCombo = nullptr;
    QComboBox* m_groupCombo = nullptr;     // 카메라 트리의 그룹. 고르거나 새 이름을 적는다. 빈 칸 = 기본 그룹
    QCheckBox* m_recordCheck = nullptr;
    QCheckBox* m_analysisCheck = nullptr;
    QSpinBox* m_captureIntervalSpin = nullptr;
    
    // ONVIF fields
    QGroupBox* m_onvifGroup = nullptr;
    QLineEdit* m_ipEdit = nullptr;
    QSpinBox* m_onvifPortSpin = nullptr;
    QLineEdit* m_usernameEdit = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLineEdit* m_onvifPathEdit = nullptr;
    
    // Profile selection
    QGroupBox* m_profileGroup = nullptr;
    QComboBox* m_mainProfileCombo = nullptr;
    QComboBox* m_subProfileCombo = nullptr;
    QPushButton* m_getProfilesBtn = nullptr;
    QLabel* m_mainProfileInfoLabel = nullptr;
    QLabel* m_subProfileInfoLabel = nullptr;
    QLineEdit* m_mainRtspUrlDisplay = nullptr;
    QLineEdit* m_subRtspUrlDisplay = nullptr;
    
    // Preview
    QGroupBox* m_previewGroup = nullptr;
    VideoWidget* m_previewWidget = nullptr;
    
    // Log
    QTextEdit* m_logEdit = nullptr;
    
    // RTSP fields
    QGroupBox* m_rtspGroup = nullptr;
    QLineEdit* m_rtspMainUrlEdit = nullptr;
    QLineEdit* m_rtspSubUrlEdit = nullptr;
    QLineEdit* m_rtspUsernameEdit = nullptr;
    QLineEdit* m_rtspPasswordEdit = nullptr;
    
    // Buttons
    QPushButton* m_testButton = nullptr;
    QPushButton* m_okButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    
    QString m_editingCameraId;
    QString m_storedUsername;        // 수정 모드: 엔진에 저장된 계정 이름
    bool m_hasStoredPassword = false;

    // 수정 모드이고 계정 이름을 그대로 둔 채 비밀번호 칸을 비워 두었다: 엔진에 저장된 계정을 쓴다.
    bool usesStoredAccount() const;
    // ONVIF 요청에 쓸 계정을 정한다 (입력한 계정 또는 엔진에 저장된 계정).
    void applyOnvifAccount();
    void startRelayPreview();
    QString m_deviceServiceUrl;
    QString m_mediaServiceUrl;
    QString m_mainProfileToken;
    QString m_subProfileToken;
    QString m_mainRtspUrl;
    QString m_subRtspUrl;
    QList<OnvifProfile> m_profiles;
    QStringList m_fallbackMediaUrls;
    bool m_useGetServices = true;
    int m_pendingStreamUriRequests = 0;
};

#endif // ADD_CAMERA_DIALOG_H
