#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QDir>
#include <QElapsedTimer>
#include <QTextStream>
#include <opencv2/imgcodecs.hpp>
#include <map>
#include <set>
#include <algorithm>
#include <stdexcept>
#include "facerecognizer.h"
#include "facematcher.h"
#include "appconfig.h"

QJsonDocument readJson(const QString& path) {
    QFile file(path);if(!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot open "+path.toStdString());
    QJsonParseError error;auto doc=QJsonDocument::fromJson(file.readAll(),&error);
    if(error.error!=QJsonParseError::NoError) throw std::runtime_error("Invalid JSON");return doc;
}
void saveJson(const QString& path,const QJsonObject& object) {
    QFile file(path);if(!file.open(QIODevice::WriteOnly)) throw std::runtime_error("Cannot save report");
    file.write(QJsonDocument(object).toJson());
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    if(argc!=3) {qCritical("Usage: DoorLearningEvaluate prepared_folder output_folder");return 2;}
    try {
        const QDir prepared(QString::fromLocal8Bit(argv[1]));const QString output=QString::fromLocal8Bit(argv[2]);
        QDir().mkpath(output);
        const auto images=readJson(prepared.filePath("images.json")).object();
        const auto pairs=readJson(prepared.filePath("pairs.json")).array();
        FaceRecognizer recognizer(AppConfig::recognizerPath().toStdString());
        std::map<QString,std::vector<float>> features;
        QJsonArray failures;
        std::vector<double> latency;
        int done=0;
        for(auto it=images.begin();it!=images.end();++it) {
            try {
                const auto bgr=cv::imread(prepared.filePath(it.value().toString()).toStdString());
                auto feature=recognizer.extract(bgr);
                if(!FaceMatcher::l2Normlize(feature)) throw std::runtime_error("Invalid norm");
                features.emplace(it.key(),std::move(feature));
                if(done>=10) latency.push_back(recognizer.lastTimings().inferenceMs);
            } catch(const std::exception& e) {failures.append(QJsonObject{{"image",it.key()},{"error",e.what()}});}
            ++done;
            if(done%250==0) {QTextStream(stdout)<<"Features "<<done<<"/"<<images.size()<<endl;}
        }
        struct Scored {double score;bool same;};std::vector<Scored> scored;
        QJsonArray pairScores;
        int genuine=0,impostor=0,falseAccept=0,falseReject=0,skipped=0;
        for(const auto& item:pairs) {
            const auto pair=item.toObject();const auto first=features.find(pair["first"].toString());
            const auto second=features.find(pair["second"].toString());
            if(first==features.end() || second==features.end()) {++skipped;continue;}
            double score=0;if(!FaceMatcher::consineSimilarity(first->second,second->second,score)) {++skipped;continue;}
            const bool same=pair["same"].toBool();scored.push_back({score,same});
            if(same) {++genuine;if(score<0.5) ++falseReject;}
            else {++impostor;if(score>=0.5) ++falseAccept;}
            pairScores.append(QJsonObject{{"first",pair["first"]},{"second",pair["second"]},
                {"same",same},{"fold",pair["fold"]},{"cosine",score}});
        }
        if(genuine==0 || impostor==0) throw std::runtime_error("Need both genuine and impostor pairs");
        std::sort(scored.begin(),scored.end(),[](const Scored& a,const Scored& b){return a.score>b.score;});
        QJsonArray roc;roc.append(QJsonObject{{"far",0.0},{"tpr",0.0},{"threshold",1.000001}});
        double auc=0,lastFar=0,lastTpr=0,eer=1,eerThreshold=1,bestGap=2;
        int tp=0,fp=0;
        for(std::size_t i=0;i<scored.size();) {
            const double threshold=scored[i].score;
            do {if(scored[i].same) ++tp;else ++fp;++i;} while(i<scored.size() && scored[i].score==threshold);
            const double far=static_cast<double>(fp)/impostor,tpr=static_cast<double>(tp)/genuine;
            auc+=(far-lastFar)*(tpr+lastTpr)*0.5;lastFar=far;lastTpr=tpr;
            if(std::abs(far-(1-tpr))<bestGap) {bestGap=std::abs(far-(1-tpr));eer=(far+1-tpr)*0.5;eerThreshold=threshold;}
            roc.append(QJsonObject{{"threshold",threshold},{"far",far},{"tpr",tpr}});
        }
        // 额外做有限规模开放集 1:N 检查；按身份排序确定样本，不选择高分样本。
        std::map<QString,std::vector<QString>> identities;
        for(const auto& f:features) identities[f.first.section('/',0,0)].push_back(f.first);
        std::vector<std::vector<float>> gallery;std::vector<QString> galleryIds;
        std::vector<std::pair<QString,QString>> probes;
        int unknownIds=0;
        for(const auto& identity:identities) {
            if(gallery.size()<100 && identity.second.size()>=2) {
                gallery.push_back(features.at(identity.second[0]));galleryIds.push_back(identity.first);
                for(std::size_t i=1;i<identity.second.size() && i<5;++i) probes.push_back({identity.first,identity.second[i]});
            } else if(unknownIds<50) {++unknownIds;probes.push_back({QString(),identity.second[0]});}
        }
        int known=0,correct=0,wrong=0,rejected=0,unknown=0,unknownAccepted=0;
        for(const auto& probe:probes) {
            double score=0;const int best=FaceMatcher::findBestMatch(features.at(probe.second),gallery,score);
            if(probe.first.isEmpty()) {++unknown;if(best>=0 && score>=0.5) ++unknownAccepted;}
            else {++known;if(best<0 || score<0.5) ++rejected;else if(galleryIds[best]==probe.first) ++correct;else ++wrong;}
        }
        std::sort(latency.begin(),latency.end());
        QJsonObject summary{{"model",AppConfig::recognizerPath()},{"model_key",AppConfig::modelKey()},
            {"threshold",0.5},{"prepared_images",images.size()},{"extracted_images",int(features.size())},
            {"pairs_total",pairs.size()},{"pairs_evaluated",int(scored.size())},{"pairs_skipped",skipped},
            {"genuine_pairs",genuine},{"impostor_pairs",impostor},{"false_accepts",falseAccept},{"false_rejects",falseReject},
            {"far",double(falseAccept)/impostor},{"frr",double(falseReject)/genuine},
            {"accuracy",1.0-double(falseAccept+falseReject)/scored.size()},
            {"auc",auc},{"eer_approx",eer},{"eer_threshold_descriptive_only",eerThreshold},
            {"inference_median_ms",latency.empty()?0:latency[latency.size()/2]},
            {"inference_p95_ms",latency.empty()?0:latency[std::size_t((latency.size()-1)*0.95)]},
            {"open_set",QJsonObject{{"gallery_identities",int(gallery.size())},{"known_probes",known},
                {"correct_identifications",correct},{"wrong_identifications",wrong},{"known_rejected",rejected},
                {"unknown_identities",unknownIds},{"unknown_probes",unknown},{"unknown_accepted",unknownAccepted}}},
            {"scope","Cached RetinaFace-aligned LFW; fixed threshold 0.5. Descriptive evaluation, not independent threshold calibration or camera end-to-end accuracy."}};
        saveJson(output+"/summary.json",summary);
        saveJson(output+"/details.json",QJsonObject{{"scores",pairScores},{"roc",roc},{"failures",failures}});
        QTextStream(stdout)<<QJsonDocument(summary).toJson()<<endl;return failures.isEmpty() && skipped==0 ? 0:1;
    } catch(const std::exception& e) {qCritical("%s",e.what());return 2;}
}
