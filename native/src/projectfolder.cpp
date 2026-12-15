#include "projectfolder.h"
#include <QtWidgets>

namespace ps {
namespace {
const QRegularExpression forbidden(R"([<>:"/\\|?*\x00-\x1F])");
const QRegularExpression reserved(R"(^(CON|PRN|AUX|NUL|CONIN\$|CONOUT\$|(?:COM|LPT)[1-9¹²³])$)",
                                  QRegularExpression::CaseInsensitiveOption);
// Leave room for ".psproj" in the Windows filename, in UTF-16 code units.
constexpr int maxName = 255 - 7;

QString defaultName(QString name) {
    name = name.trimmed().replace(forbidden, "_");
    if (reserved.match(name.section('.', 0, 0).trimmed()).hasMatch())
        name.prepend('_');
    name.truncate(maxName);
    if (!name.isEmpty() && name.back().isHighSurrogate())
        name.chop(1);
    name.remove(QRegularExpression(R"([.\s]+$)"));
    return name.isEmpty() ? QStringLiteral("新工程") : name;
}
} // namespace

QString projectFolderError(const QString &name) {
    if (name.trimmed().isEmpty())
        return "请输入工程名称";
    if (name == "." || name == ".." || forbidden.match(name).hasMatch())
        return "请输入单个文件夹名称，不能包含路径或非法字符";
    if (name != name.trimmed() || name.endsWith('.'))
        return "名称前后不能有空格，末尾不能有句点";
    if (name.size() > maxName)
        return "工程名称过长，请缩短名称";
    if (reserved.match(name.section('.', 0, 0).trimmed()).hasMatch())
        return "该名称由 Windows 保留，请换一个名称";
    return {};
}

QString chooseProjectFolder(QWidget *parent, const QString &suggestedName, const QString &baseDir,
                            bool saveAs) {
    QDialog dialog(parent);
    dialog.setObjectName("projectFolderDialog");
    dialog.setWindowTitle(saveAs ? "工程另存为" : "新建工程");
    dialog.setMinimumWidth(510);
    auto form = new QFormLayout(&dialog);
    form->setContentsMargins(20, 20, 20, 20);
    form->setSpacing(10);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto name = new QLineEdit(defaultName(suggestedName));
    name->setObjectName("projectName");
    form->addRow("工程名称", name);
    auto row = new QHBoxLayout;
    auto location = QDir(baseDir).absolutePath();
    if (baseDir.isEmpty() || !QDir(location).exists())
        location = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (location.isEmpty() || !QDir(location).exists())
        location = QDir::homePath();
    auto folder = new QLineEdit(QDir::toNativeSeparators(location));
    folder->setObjectName("projectParent");
    auto browse = new QPushButton("浏览…");
    browse->setObjectName("browseParent");
    browse->setAutoDefault(false);
    row->addWidget(folder, 1);
    row->addWidget(browse);
    form->addRow("保存位置", row);
    auto preview = new QLabel;
    preview->setObjectName("projectPreview");
    preview->setTextFormat(Qt::PlainText);
    preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    preview->setMinimumHeight(5 * preview->fontMetrics().lineSpacing() + 4);
    form->addRow("将创建", preview);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto submit = buttons->button(QDialogButtonBox::Save);
    submit->setObjectName("primary");
    submit->setText(saveAs ? "另存为" : "创建工程");
    submit->setDefault(true);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    form->addRow(buttons);
    QString target;
    auto update = [&] {
        const auto stem = name->text();
        const auto path = QDir::fromNativeSeparators(folder->text().trimmed());
        const QDir base(path);
        const auto proposed = base.absoluteFilePath(stem);
        auto error = projectFolderError(stem);
        if (error.isEmpty()) {
            if (!QDir::isAbsolutePath(path) || !base.exists())
                error = "请选择已有的父文件夹";
            else if (QFileInfo::exists(proposed) || QFileInfo(proposed).isSymLink())
                error = "同名文件或文件夹已存在，请换一个名称或位置";
        }
        target = error.isEmpty() ? proposed : QString();
        submit->setEnabled(error.isEmpty());
        auto files = [](const QString &label) {
            const auto prefix = label + QDir::separator();
            return prefix + label + ".psproj\n" + prefix + "points.json\n" + prefix + "layout.json\n" +
                   prefix + "HMI" + QDir::separator() + "\n" + prefix +
                   QDir::toNativeSeparators("data/history.duckdb");
        };
        preview->setToolTip(error.isEmpty() ? files(stem) : error);
        const auto shortName = preview->fontMetrics().elidedText(stem, Qt::ElideMiddle, 144);
        preview->setText(error.isEmpty() ? files(shortName) : error);
    };
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        const auto path = QFileDialog::getExistingDirectory(&dialog, "选择工程的父文件夹", folder->text());
        if (!path.isEmpty())
            folder->setText(QDir::toNativeSeparators(path));
    });
    QObject::connect(name, &QLineEdit::textChanged, &dialog, update);
    QObject::connect(folder, &QLineEdit::textChanged, &dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        update();
        if (!target.isEmpty())
            dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    name->selectAll();
    name->setFocus();
    return dialog.exec() == QDialog::Accepted ? target : QString();
}
} // namespace ps
