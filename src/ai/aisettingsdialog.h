#pragma once

#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;

// Настройки чата с ИИ: сервис (Claude или OpenAI-совместимый, включая локальные
// Ollama и LM Studio), адрес, ключ API (в хранилище секретов), модель, длина
// ответа и права ИИ. Изменения сохраняются сразу.
class AiSettingsDialog : public QDialog
{
    Q_OBJECT
public:
    explicit AiSettingsDialog(QWidget *parent = nullptr);

private:
    void loadProvider();
    void saveProvider();
    void refreshModels();

    QComboBox *m_provider;
    QLineEdit *m_baseUrl;
    QLineEdit *m_key;
    QComboBox *m_model;
    QLabel *m_modelStatus;
    bool m_loading = false;
};
