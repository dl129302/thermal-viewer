// imageview.cpp - see imageview.h.
#include "imageview.h"

#include <QMouseEvent>
#include <QPainter>

ImageView::ImageView(QWidget *parent) : QWidget(parent) {
  setMouseTracking(true);
  setMinimumSize(400, 380);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ImageView::setImage(const QImage &img) { img_ = img; placeholder_.clear(); update(); }
void ImageView::setPlaceholder(const QString &text) { img_ = QImage(); placeholder_ = text; update(); }

// Where the picture is drawn inside the widget: as large as fits, same proportions, centred.
QRectF ImageView::target() const {
  if (img_.isNull()) return {};
  QSizeF s = img_.size();
  s.scale(size(), Qt::KeepAspectRatio);
  return QRectF(QPointF((width() - s.width()) / 2, (height() - s.height()) / 2), s);
}

// Widget position -> rendered-picture pixel; false outside the picture.
bool ImageView::toImage(const QPointF &p, double &x, double &y) const {
  QRectF r = target();
  if (r.isEmpty() || !r.contains(p)) return false;
  x = (p.x() - r.left()) * img_.width() / r.width();
  y = (p.y() - r.top()) * img_.height() / r.height();
  return true;
}

void ImageView::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.fillRect(rect(), QColor(24, 24, 24));
  if (img_.isNull()) {
    p.setPen(QColor(200, 200, 200));
    p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, placeholder_);
    return;
  }
  p.setRenderHint(QPainter::SmoothPixmapTransform);
  p.drawImage(target(), img_);
}

void ImageView::mouseMoveEvent(QMouseEvent *e) {
  double x, y;
  if (toImage(e->position(), x, y)) emit hovered(x, y); else emit left();
}

void ImageView::mousePressEvent(QMouseEvent *e) {
  double x, y;
  if (e->button() == Qt::LeftButton && toImage(e->position(), x, y)) emit clicked(x, y);
}

void ImageView::leaveEvent(QEvent *) { emit left(); }
