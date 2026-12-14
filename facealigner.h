#ifndef FACEALIGNER_H
#define FACEALIGNER_H

#include <opencv2/core.hpp>
#include <vector>

class FaceAligner
{
public:

    static bool align(const cv::Mat& image,
                      const std::vector<cv::Point2f>& landmarks,
                      cv::Mat& alignedFace);
};

#endif
