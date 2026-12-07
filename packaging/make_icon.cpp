// Draws the app icon: a rounded tile with a thermal-camera style hot spot in the Iron palette.
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <cmath>
int main(int, char **v) {
  const int N = 1024, M = 100, R = 185;   // canvas, margin, corner radius (macOS icon grid)
  cv::Mat heat(N, N, CV_32F);
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
    auto g = [&](double cx, double cy, double s, double a) { double d = ((x-cx)*(x-cx)+(y-cy)*(y-cy))/(2*s*s); return a*std::exp(-d); };
    heat.at<float>(y, x) = (float)(0.10 + g(560, 470, 170, 0.95) + g(380, 650, 120, 0.55) + g(700, 720, 90, 0.35) + 0.12*y/N);
  }
  cv::Mat g8; heat.convertTo(g8, CV_8U, 255.0 / 1.15);
  cv::Mat col; cv::applyColorMap(g8, col, cv::COLORMAP_INFERNO);
  // crosshair on the hottest point, like the viewer's marker
  cv::drawMarker(col, {560, 470}, {255,255,255}, cv::MARKER_CROSS, 150, 22, cv::LINE_AA);
  cv::circle(col, {560, 470}, 120, {255,255,255}, 14, cv::LINE_AA);
  cv::Mat mask = cv::Mat::zeros(N, N, CV_8U);
  cv::Rect box(M, M, N - 2*M, N - 2*M);
  cv::rectangle(mask, cv::Rect(box.x + R, box.y, box.width - 2*R, box.height), 255, -1);
  cv::rectangle(mask, cv::Rect(box.x, box.y + R, box.width, box.height - 2*R), 255, -1);
  for (cv::Point c : {cv::Point(box.x+R, box.y+R), cv::Point(box.br().x-R-1, box.y+R), cv::Point(box.x+R, box.br().y-R-1), cv::Point(box.br().x-R-1, box.br().y-R-1)})
    cv::circle(mask, c, R, 255, -1, cv::LINE_AA);
  cv::Mat out; cv::cvtColor(col, out, cv::COLOR_BGR2BGRA);
  std::vector<cv::Mat> ch; cv::split(out, ch); ch[3] = mask; cv::merge(ch, out);
  cv::imwrite(v[1], out);
}
