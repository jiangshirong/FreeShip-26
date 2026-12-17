// SPDX-License-Identifier: GPL-3.0-or-later
// OpenFOAM run-time restraint for the FS26 moving propeller disk.
#include "rigidBodyRestraint.H"
#include "rigidBodyMotion_pointMeshMover.H"
#include "fvModels.H"
#include "rigidBodyPropellerDisk.H"
#include "addToRunTimeSelectionTable.H"

namespace Foam::RBD::restraints {

class fs26PropellerReaction final : public restraint
{
    mutable bool recordedLoad_ = false;

public:
    TypeName("fs26PropellerReaction");

    fs26PropellerReaction
    (
        const word& name,
        const dictionary& dict,
        const rigidBodyModel& model
    )
    :
        restraint(name, dict, model)
    {
        Info << "Loading FS26 propeller reaction about the case origin" << endl;
    }

    autoPtr<restraint> clone() const override
    {
        return autoPtr<restraint>(new fs26PropellerReaction(*this));
    }

    void write(Ostream& stream) const override
    {
        restraint::write(stream);
    }

    void restrain
    (
        scalarField&,
        Field<spatialVector>& forces,
        const rigidBodyModelState&
    ) const override
    {
        const auto& mover = refCast<const pointMeshMovers::rigidBodyMotion>(model_);
        const auto& mesh = refCast<const fvMesh>(mover.poly());
        const auto& models = fvModels::New(mesh);
        forAll(models, i)
        {
            const auto* disk = dynamic_cast<const fv::rigidBodyPropellerDisk*>(&models[i]);
            if (!disk || disk->bodyID() != bodyIndex_) continue;

            const vector force = disk->force();
            // The RBD integrator transforms this spatial force from the case
            // origin to the moving body. Shift from the disk to the case
            // origin here so the translation to the body occurs only once.
            const vector centre = disk->centre();
            const vector diskMoment = disk->moment();
            const vector moment = diskMoment + (centre ^ force);
            forces[masterBodyIndex_] += spatialVector(moment, force);
            if (!recordedLoad_ && magSqr(force) > small)
            {
                Info << "FS26 propeller reaction: centre " << centre << " force "
                    << force << " disk moment " << diskMoment << " case moment "
                    << moment << endl;
                recordedLoad_ = true;
            }
            return;
        }
        FatalErrorInFunction << "No attached propeller disk for "
            << model_.name(bodyIndex_) << exit(FatalError);
    }
};

defineTypeNameAndDebug(fs26PropellerReaction, 0);
addToRunTimeSelectionTable(restraint, fs26PropellerReaction, dictionary);

} // namespace Foam::RBD::restraints
