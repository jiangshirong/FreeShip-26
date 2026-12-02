// SPDX-License-Identifier: GPL-2.0-or-later
#include "fbm_encoding_detector.h"
#include "fbm_codec.h"
#include "fbm_text.h"
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <algorithm>
#include <array>
#include <stdexcept>

namespace fs::document {
namespace {
const std::array<QString,4> encodings{"utf-8","cp1251","cp1252","cp936"};
struct Weights {
    std::array<QHash<int,std::array<double,4>>,2> tables;
    QJsonObject thresholds;
};
const Weights& model(){
    static const auto weights=[]{
        QFile resource(":/freeship/encoding-model.qt");
        if(!resource.open(QIODevice::ReadOnly))throw std::runtime_error("Embedded FBM encoding model is missing");
        const auto root=QJsonDocument::fromJson(qUncompress(resource.readAll())).object();
        const auto labels=root["encodings"].toArray();
        const auto tables=root["weights"].toArray();
        if(root["format"].toInt()!=1||labels.size()!=4||tables.size()!=2)
            throw std::runtime_error("Invalid embedded FBM encoding model");
        for(int i=0;i<4;++i)if(labels.at(i).toString()!=encodings[size_t(i)])
            throw std::runtime_error("Incompatible FBM encoding model labels");
        Weights result;
        result.thresholds=root["thresholds"].toObject();
        for(int group=0;group<2;++group){
            const auto table=tables.at(group).toObject();
            for(auto it=table.constBegin();it!=table.constEnd();++it){
                const auto row=it.value().toArray();
                if(row.size()!=4)throw std::runtime_error("Invalid FBM encoding model weights");
                result.tables[size_t(group)].insert(it.key().toInt(),
                    {row[0].toDouble(),row[1].toDouble(),row[2].toDouble(),row[3].toDouble()});
            }
        }
        return result;
    }();
    return weights;
}
struct Features {
    std::array<QHash<int,qsizetype>,2> counts;
    std::array<qsizetype,2> totals{};
    bool asciiLetter=false;
};
Features features(const QList<QByteArrayView>& fields){
    Features result;
    for(const auto field:fields){
        int previous=-1;
        bool asciiLetter=false,nonAscii=false;
        for(const unsigned char byte:field){
            if(byte>=128){++result.counts[0][byte];++result.totals[0];nonAscii=true;}
            if(previous>=0&&(previous>=128||byte>=128)){
                ++result.counts[1][previous*256+byte];
                ++result.totals[1];
            }
            asciiLetter|=(byte>='A'&&byte<='Z')||(byte>='a'&&byte<='z');
            previous=byte;
        }
        result.asciiLetter|=nonAscii&&asciiLetter;
    }
    return result;
}
std::array<double,4> score(const Features& observed){
    std::array<double,4> result{};
    if(!observed.totals[0])return result;
    const auto& weights=model().tables;
    for(size_t group=0;group<2;++group){
        if(!observed.totals[group])continue;
        const double factor=(group==0?0.4:0.6)/double(observed.totals[group]);
        const auto& counts=observed.counts[group];
        // Sum in byte order so the rank does not depend on the randomized hash seed.
        auto keys=counts.keys();
        std::sort(keys.begin(),keys.end());
        for(const int key:keys){
            const auto row=weights[group].constFind(key);
            if(row==weights[group].constEnd())continue;
            for(size_t i=0;i<result.size();++i)result[i]+=factor*counts.value(key)*(*row)[i];
        }
    }
    return result;
}
bool readable(const QString& text){
    for(const auto c:text)
        if(c.category()==QChar::Other_Control&&c!='\n'&&c!='\r'&&c!='\t')return false;
    return true;
}
}

FbmEncodingAssessment assessFbmEncoding(const QByteArray& bytes){
    QList<QByteArrayView> fields;
    const auto metadata=Fbm::inspectText(bytes,fields);
    const auto declared=metadata.value("fbm_text_encoding");
    if(!declared.isUndefined()&&declared!="UTF-8")throw std::invalid_argument("Unsupported FBM text encoding marker");

    FbmEncodingAssessment assessment;
    assessment.declared=!declared.isUndefined();
    const auto observed=assessment.declared?Features{}:features(fields);
    const auto scores=score(observed);
    std::array<bool,4> available{true,true,true,true};
    if(assessment.declared)available={true,false,false,false};
    auto clean=available;
    std::array<std::array<bool,4>,4> equal;
    for(auto& row:equal)row.fill(true);
    std::array<QStringList,4> nonAsciiPreviews, asciiPreviews;
    for(const auto field:fields){
        const auto bytes=field.toByteArray();
        const bool nonAscii=std::any_of(field.begin(),field.end(),[](unsigned char c){return c>=128;});
        std::array<QString,4> texts;
        for(size_t i=0;i<4;++i){
            if(!available[i])continue;
            try{
                texts[i]=decodeFbmText(bytes,encodings[i]);
                clean[i]=clean[i]&&(assessment.declared||readable(texts[i]));
            }catch(const std::invalid_argument&){
                available[i]=false;
            }
            if(!available[i])continue;
            for(size_t j=0;j<i;++j)equal[i][j]=equal[j][i]=equal[i][j]&&texts[i]==texts[j];
            auto& examples=nonAscii?nonAsciiPreviews[i]:asciiPreviews[i];
            if(examples.size()>=5)continue;
            auto value=texts[i].left(120).simplified();
            if(texts[i].size()>120)value+=QStringLiteral("…");
            if(!value.isEmpty()&&!examples.contains(value))examples.append(value);
        }
    }
    QList<int> ranked;
    // Use the default display order until there is a selection to prioritize.
    for(const int i:{2,1,3,0}){
        FbmEncodingChoice choice;
        choice.encoding=encodings[size_t(i)];
        choice.available=available[size_t(i)];
        if(choice.available){
            choice.preview=(nonAsciiPreviews[size_t(i)]+asciiPreviews[size_t(i)]).mid(0,5);
            if(clean[size_t(i)])ranked.append(i);
        }
        assessment.choices.append(std::move(choice));
    }
    if(ranked.isEmpty())return assessment;
    std::stable_sort(ranked.begin(),ranked.end(),[&](int a,int b){return scores[size_t(a)]>scores[size_t(b)];});
    const int first=ranked.front();
    const auto runner=std::find_if(ranked.begin(),ranked.end(),[&](int index){
        return !equal[size_t(index)][size_t(first)];
    });
    const auto availableCount=std::count(available.begin(),available.end(),true);
    assessment.equivalent=ranked.size()>1&&ranked.size()==availableCount&&runner==ranked.end();
    if(ranked.size()==1)assessment.identified=encodings[size_t(first)];
    else if(runner!=ranked.end()&&observed.totals[0]&&(observed.totals[0]>1||observed.asciiLetter)){
        const char* bucket=observed.totals[0]<4?"1-3":observed.totals[0]<12?"4-11":"12+";
        const auto threshold=model().thresholds.value(QLatin1String(bucket));
        if(threshold.isDouble()&&scores[size_t(first)]-scores[size_t(*runner)]>=threshold.toDouble())
            assessment.identified=encodings[size_t(first)];
    }
    const auto preferred=assessment.equivalent&&available[0]?encodings[0]:assessment.identified;
    if(!preferred.isEmpty()){
        const auto found=std::find_if(assessment.choices.begin(),assessment.choices.end(),[&](const auto& choice){
            return choice.encoding==preferred;
        });
        std::rotate(assessment.choices.begin(),found,found+1);
    }
    return assessment;
}
}
