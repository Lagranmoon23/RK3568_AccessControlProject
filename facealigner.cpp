#include "facealigner.h"
#include <opencv2/imgproc.hpp>
#include <opencv2/calib3d.hpp>
#include <cmath>

bool FaceAligner::align(const cv::Mat& image,
                        const std::vector<cv::Point2f>& landmarks,
                        cv::Mat& alignedFace)
{
    if(image.empty())
    {
        return false;
    }

    if(image.type()!=CV_8UC3)
    {
        return false;
    }

    if(landmarks.size()!=5)
    {
        return false;
    }

    for(const auto& point:landmarks)
    {
        if(!std::isfinite(point.x)||!std::isfinite(point.y))
        {
            return false;
        }
    }

    static const std::vector<cv::Point2f> dstPoints={
        {38.2946f,51.6963f},
        {73.5318f,51.5014f},
        {56.0252f,71.7366f},
        {41.5493f,92.3655f},
        {70.7299f,92.2041f}
    };

    cv::Mat transformMatrix=cv::estimateAffinePartial2D(
                landmarks,
                dstPoints);

    if(transformMatrix.empty())
    {
        return false;
    }

    if(!cv::checkRange(transformMatrix))
    {
        return false;
    }

    if(std::hypot(transformMatrix.at<double>(0,0),
                  transformMatrix.at<double>(1,0))<=1e-8)
    {
        return false;
    }

    cv::Mat output;

    cv::warpAffine(image,output,transformMatrix,cv::Size(112,112),
                   cv::INTER_LINEAR,cv::BORDER_CONSTANT,cv::Scalar(0,0,0));

    if(output.empty())
    {
        return false;
    }

    alignedFace=output;

    return true;
}
