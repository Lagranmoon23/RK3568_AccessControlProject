#include "facematcher.h"

#include <cmath>
#include <algorithm>

constexpr std::size_t FaceMatcher::FeatureDim;

int FaceMatcher::findBestMatch(const std::vector<float>& feature,
                              const std::vector<std::vector<float>>& templates,
                              double& similarity)
{
    int best = -1;
    similarity = -1.0;
    for (std::size_t i = 0; i < templates.size(); ++i) {
        double score = 0;
        if (consineSimilarity(feature, templates[i], score)
            && (best < 0 || score > similarity)) {
            best = static_cast<int>(i);
            similarity = score;
        }
    }
    return best;
}

namespace
{
    constexpr double kMinNorm=1e-12;

    constexpr double kMinSquareNorm=kMinNorm*kMinNorm;

    constexpr double kUnitTolerance=1e-6;
}

bool FaceMatcher::computeSquaredNorm(const std::vector<float> &feature, double &squaredNorm)
{
    if(feature.size()!=FeatureDim)
    {
        return false;
    }

    double sum=0.0;

    for(float value:feature)
    {
        if(!std::isfinite(value))
        {
            return false;
        }

        const double x=value;

        sum+=x*x;
    }

    if(!std::isfinite(sum) || sum<kMinSquareNorm)
    {
        return false;
    }

    squaredNorm=sum;

    return true;
}

bool FaceMatcher::isValidFeature(const std::vector<float> &feature)
{
    double squaredNorm=0.0;

    return computeSquaredNorm(feature,squaredNorm);
}

bool FaceMatcher::l2Normlize(std::vector<float> &feature)
{
    double squaredNorm=0.0;

    if(!computeSquaredNorm(feature,squaredNorm))
    {
        return false;
    }

    const double norm=std::sqrt(squaredNorm);

    const double invNorm=1.0/norm;

    for(float& value:feature)
    {
        value=static_cast<float>(value*invNorm);
    }

    return true;
}

bool FaceMatcher::consineSimilarity(const std::vector<float> &a, const std::vector<float> &b, double &similarity)
{
    double squaredNormA=0.0;
    double squaredNormB=0.0;

    if(!computeSquaredNorm(a,squaredNormA) || !computeSquaredNorm(b,squaredNormB))
    {
        return false;
    }

    if(std::fabs(squaredNormA-1.0)>kUnitTolerance || std::fabs(squaredNormB-1.0)>kUnitTolerance)
    {
        return false;
    }

    double dot=0.0;

    for(std::size_t i=0;i<FeatureDim;++i)
    {
        const double x=a[i];
        const double y=b[i];

        dot+=x*y;
    }

    similarity=std::max(-1.0,std::min(1.0,dot));

    return true;
}

