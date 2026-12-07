// imageview.h - the picture area of the main window.
//
// Shows the rendered picture scaled to fit the widget (keeping its proportions, centred on a dark
// background) and translates mouse positions back into rendered-picture pixels, so the main window can
// tell which temperature cell is under the cursor or was clicked. Before the first frame it shows a
// text message instead (for example "Connecting to the camera...").
#pragma once
#include <QImage>
#include <QWidget>

class ImageView : public QWidget {
  Q_OBJECT
 public:
  explicit ImageView(QWidget *parent = nullptr);
  void setImage(const QImage &img);
  void setPlaceholder(const QString &text);
  const QImage &image() const { return img_; }

 signals:
  void hovered(double x, double y);   // in rendered-image pixels
  void clicked(double x, double y);
  void left();

 protected:
  void paintEvent(QPaintEvent *) override;
  void mouseMoveEvent(QMouseEvent *e) override;
  void mousePressEvent(QMouseEvent *e) override;
  void leaveEvent(QEvent *) override;

 private:
  QRectF target() const;
  bool toImage(const QPointF &p, double &x, double &y) const;
  QImage img_;
  QString placeholder_;
};
