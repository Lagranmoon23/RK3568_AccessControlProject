#ifndef FACEMATCHER_H
#define FACEMATCHER_H

#include <vector>
#include <cstddef>

class FaceMatcher
{
public:
    static constexpr std::size_t FeatureDim=512;

    static bool isValidFeature(const std::vector<float>& feature);

    static bool l2Normlize(std::vector<float>& feature);

    static bool consineSimilarity(const std::vector<float>& a,const std::vector<float>& b,double& similarity);

    // 返回最高相似度模板下标；-1 表示没有有效匹配。
    static int findBestMatch(const std::vector<float>& feature,
                             const std::vector<std::vector<float>>& templates,
                             double& similarity);

private:
    static bool computeSquaredNorm(const std::vector<float>& feature,double& squaredNorm);
};

#endif // FACEMATCHER_H
