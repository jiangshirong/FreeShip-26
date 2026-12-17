// SPDX-License-Identifier: GPL-2.0-or-later
// Isolated equipment only. Depth-test trim and fittings against the large
// panels behind them. A depth sort by polygon centre hides the wrong parts.
const auto ratio=qMin(2.,painter.device()->devicePixelRatioF());
const QSize pixels=size()*ratio;
QImage image(pixels,QImage::Format_ARGB32_Premultiplied);
if(!image.isNull()){
    image.fill(Qt::transparent);image.setDevicePixelRatio(ratio);
    QVector<float> depths(qsizetype(pixels.width())*pixels.height(),std::numeric_limits<float>::infinity());
    QVector<Projected> view;
    QVector<QVector3D> pos;
    view.reserve(data->points.size());pos.reserve(data->points.size());
    for(const auto& point:data->points){
        const auto p=state_->displayedPosition(point,final);
        auto q=state_->projectPoint(p);q.pixel*=ratio;
        view.append(q);pos.append(QVector3D(p.x,p.y,p.z));
    }
    QHash<fs::EntityId,QColor> inks;
    for(int i=0;i<snapshot->faces.size();++i)inks.insert(snapshot->faces[i].id,colors[i]);
    const auto cross2=[](QPointF a,QPointF b){return a.x()*b.y()-a.y()*b.x();};
    for(const auto& face:data->faces){
        const auto& f=face.points;
        if(f.size()<3)continue;
        const auto normal=QVector3D::normal(pos[f[1]]-pos[f[0]],pos[f[2]]-pos[f[0]]);
        const auto light=.78+.24*std::abs(normal.z())+.11*std::abs(normal.y());
        const auto ink=fs::arr::litEquipmentColor(inks.value(face.id),light).rgb();
        const auto& a=view[f[0]];
        for(int i=2;i<f.size();++i){
            const auto& b=view[f[i-1]];const auto& c=view[f[i]];
            if(a.reciprocalW>1e4||b.reciprocalW>1e4||c.reciprocalW>1e4)continue;
            const auto ab=b.pixel-a.pixel,ac=c.pixel-a.pixel;
            const auto det=cross2(ab,ac);if(std::abs(det)<1.e-9)continue;
            const auto bounds=QRectF(a.pixel,b.pixel).normalized();
            const int x0=int(qBound(0.,std::min(bounds.left(),c.pixel.x()),double(image.width())));
            const int x1=int(qBound(0.,std::max(bounds.right(),c.pixel.x())+1,double(image.width())));
            const int y0=int(qBound(0.,std::min(bounds.top(),c.pixel.y()),double(image.height())));
            const int y1=int(qBound(0.,std::max(bounds.bottom(),c.pixel.y())+1,double(image.height())));
            for(int y=y0;y<y1;++y){
                auto* scan=reinterpret_cast<QRgb*>(image.scanLine(y));
                auto* z=depths.data()+qsizetype(y)*image.width();
                for(int x=x0;x<x1;++x){
                    const auto delta=QPointF(x+.5,y+.5)-a.pixel;
                    const double u=cross2(delta,ac)/det,v=cross2(ab,delta)/det;
                    if(u<0||v<0||u+v>1.)continue;
                    const auto d=a.depth+(b.depth-a.depth)*u+(c.depth-a.depth)*v;
                    if(d<z[x]){z[x]=float(d);scan[x]=ink;}
                }
            }
        }
    }
    painter.drawImage(QPointF(),image);
}
